#include "scripting/script_runtime.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "scripting/luau_host.h"
#include "scripting/plugin_bindings.h"
#include "scripting/plugin_exit_reason.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_state_store.h"
#include "scripting/runtime/script_event.h"
#include "scripting/runtime/script_health.h"
#include "scripting/script_api_context.h"
#include "scripting/script_worker_pool.h"
#include "scripting/ui_prelude.h"
#include "shell/wayland/clipboard_service.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <ranges>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace scripting {
  namespace {
    constexpr Logger kLog("script-runtime");
    constexpr std::size_t kMaxQueuedEvents = 64;
    std::atomic<int> g_shutdownSignal{0};

    // True when `path` resolves to the same value (or to nothing) in both snapshots.
    bool configValueEqual(const toml::table* previous, const toml::table* current, std::string_view path) {
      const toml::node* before = previous != nullptr ? previous->at_path(path).node() : nullptr;
      const toml::node* after = current != nullptr ? current->at_path(path).node() : nullptr;
      if (before == nullptr || after == nullptr) {
        return before == after;
      }
      return toml::node_view<const toml::node>(before) == toml::node_view<const toml::node>(after);
    }

    // Unique per-State id, used to tag and clean up this runtime's state-store watchers.
    std::uint64_t nextStateToken() {
      static std::atomic<std::uint64_t> counter{1};
      return counter.fetch_add(1, std::memory_order_relaxed);
    }

    // Every plugin call shares one CPU ceiling regardless of its event source, spent in
    // worker-thread CPU time (see threadCpuTime() in script_caller.cpp).
    constexpr auto kCallBudget = std::chrono::milliseconds(25);

    template <typename... Handlers> struct Overloaded : Handlers... {
      using Handlers::operator()...;
    };

    // The optional globals a loaded script defines.
    struct ScriptHandlers {
      bool onActivate = false;
      bool onConfigChanged = false;
      bool onScroll = false;
      bool onKey = false;
      bool update = false;
    };

    void mergePatch(ScriptPatch& dest, const ScriptPatch& src) {
      if (src.text.has_value()) {
        dest.text = src.text;
      }
      if (src.glyph.has_value()) {
        dest.glyph = src.glyph;
      }
      if (src.image.has_value()) {
        dest.image = src.image;
      }
      if (src.tooltip.has_value()) {
        dest.tooltip = src.tooltip;
      }
      if (src.fontFamily.has_value()) {
        dest.fontFamily = src.fontFamily;
      }
      if (src.fontBaseline.has_value()) {
        dest.fontBaseline = src.fontBaseline;
      }
      if (src.textColor.has_value()) {
        dest.textColor = src.textColor;
      }
      if (src.glyphColor.has_value()) {
        dest.glyphColor = src.glyphColor;
      }
      if (src.visible.has_value()) {
        dest.visible = src.visible;
      }
      if (src.updateIntervalMs.has_value()) {
        dest.updateIntervalMs = src.updateIntervalMs;
      }
      if (src.label.has_value()) {
        dest.label = src.label;
      }
      if (src.iconOn.has_value()) {
        dest.iconOn = src.iconOn;
      }
      if (src.iconOff.has_value()) {
        dest.iconOff = src.iconOff;
      }
      if (src.active.has_value()) {
        dest.active = src.active;
      }
      if (src.enabled.has_value()) {
        dest.enabled = src.enabled;
      }
      if (src.launcherResults.has_value()) {
        dest.launcherResults = src.launcherResults;
      }
      if (src.uiTree.has_value()) {
        dest.uiTree = src.uiTree;
      }
      if (src.wantsSecondTicks.has_value()) {
        dest.wantsSecondTicks = src.wantsSecondTicks;
      }
      if (src.needsFrameTick.has_value()) {
        dest.needsFrameTick = src.needsFrameTick;
      }
    }

    void mergeResult(ScriptResult& dest, const ScriptResult& src) {
      mergePatch(dest.patch, src.patch);
      dest.sideEffects.insert(dest.sideEffects.end(), src.sideEffects.begin(), src.sideEffects.end());
      dest.ok = dest.ok && src.ok;
      dest.timedOut = dest.timedOut || src.timedOut;
      if (!src.error.empty()) {
        dest.error = src.error;
      }
      if (src.hasOnIpcKnown) {
        dest.hasOnIpc = src.hasOnIpc;
        dest.hasOnIpcKnown = true;
      }
      if (src.modulePathsKnown) {
        dest.modulePathsKnown = true;
        dest.modulePaths = src.modulePaths;
      }
      dest.unhealthy = dest.unhealthy || src.unhealthy;
    }

    void showScriptNotification(const ScriptSideEffect& effect, const ScriptEventSink& sink) {
      auto* manager = notify::instance();
      if (manager == nullptr) {
        return;
      }
      InternalNotificationActionHandler actionHandler;
      if (!effect.notificationActions.empty()) {
        actionHandler = [sink, onAction = effect.extra, context = effect.notificationContext](
                            const std::string& actionKey, const std::string& activationToken
                        ) {
          ScriptArgs args{actionKey};
          if (context.has_value()) {
            args.push_back(*context);
          }
          (void)sink(
              NotificationActionEvent{
                  .functionName = onAction, .args = std::move(args), .activationToken = activationToken
              }
          );
        };
      }
      manager->addOrReplace(
          NotificationRequest{
              .appName = "Pollen Desktop",
              .summary = effect.title,
              .body = effect.body,
              .urgency = effect.kind == ScriptSideEffectKind::NotifyError ? Urgency::Critical : Urgency::Normal,
              .origin = NotificationOrigin::Internal,
              .actions = effect.notificationActions,
              .actionHandler = std::move(actionHandler),
          }
      );
    }

    // Applies what a finished call asked of the shell. Main thread only. Watches and one-shot results report back
    // through `sink`.
    void applySideEffects(
        const std::vector<ScriptSideEffect>& effects, ScriptApiContext& api, ClipboardService* clipboard,
        const ScriptRuntime::TogglePanelCallback& togglePanelCallback, const ScriptEventSink& sink
    ) {
      for (const auto& effect : effects) {
        const ScriptCallbackTarget target{.hostId = effect.hostId, .callbackRef = effect.callbackRef};
        switch (effect.kind) {
        case ScriptSideEffectKind::Log:
          kLog.info("{}", effect.title);
          break;
        case ScriptSideEffectKind::NotifyInfo:
        case ScriptSideEffectKind::NotifyError:
          showScriptNotification(effect, sink);
          break;
        case ScriptSideEffectKind::OpenPath:
          (void)net::openFile(effect.title, effect.extra);
          break;
        case ScriptSideEffectKind::RevealPath:
          (void)net::revealFile(effect.title, effect.extra);
          break;
        case ScriptSideEffectKind::CopyToClipboard:
          if (clipboard == nullptr || !clipboard->copyText(effect.title, effect.body)) {
            kLog.warn("scripted clipboard copy failed");
          }
          break;
        case ScriptSideEffectKind::SetWallpaperEnabled:
          api.invokeWallpaperEnabled(effect.title, effect.flag);
          break;
        case ScriptSideEffectKind::SetWallpaper:
          api.invokeSetWallpaper(effect.title, effect.body);
          break;
        case ScriptSideEffectKind::SetWallpaperMask:
          api.invokeSetWallpaperMask(effect.hostId, effect.title, effect.body, effect.extra);
          break;
        case ScriptSideEffectKind::TogglePanel:
          if (togglePanelCallback) {
            togglePanelCallback(effect.title);
          } else {
            api.invokeTogglePanel(effect.title);
          }
          break;
        case ScriptSideEffectKind::OpenPluginSettings:
          api.invokeOpenPluginSettings(effect.title);
          break;
        case ScriptSideEffectKind::LoadSound: {
          auto error = api.invokeLoadSound(effect.hostId, effect.title, effect.body);
          const bool ok = !error.has_value();
          (void)sink(SoundLoadResultEvent{.target = target, .ok = ok, .error = std::move(error).value_or("")});
          break;
        }
        case ScriptSideEffectKind::PlaySound:
          api.invokePlaySound(effect.hostId, effect.title);
          break;
        case ScriptSideEffectKind::IdleWatch:
          api.invokeIdleWatch(
              effect.hostId, effect.callbackRef, effect.timeoutMs, effect.flag,
              [sink, target](bool idle) { (void)sink(IdleWatchEvent{.target = target, .idle = idle}); }
          );
          break;
        case ScriptSideEffectKind::IdleUnwatch:
          api.invokeIdleUnwatch(effect.hostId, effect.callbackRef);
          break;
        case ScriptSideEffectKind::LayerCommand:
          api.invokeLayerCommand(effect.layerCommand, effect.title, effect.layerPatch);
          break;
        case ScriptSideEffectKind::ShowOsd:
          api.invokeShowOsd(effect.title, effect.body, effect.number, effect.flag);
          break;
        case ScriptSideEffectKind::MediaCommand:
          api.invokeMediaCommand(effect.mediaCommand, effect.number.value_or(0.0));
          break;
        case ScriptSideEffectKind::NightLightCommand:
          api.invokeNightLightCommand(effect.nightLightCommand, effect.flag);
          break;
        case ScriptSideEffectKind::NightLightWatch:
          api.watchNightLight(effect.hostId, effect.callbackRef, [sink, target](ScriptNightLightState state) {
            (void)sink(NightLightWatchEvent{.target = target, .state = std::move(state)});
          });
          break;
        case ScriptSideEffectKind::NightLightUnwatch:
          api.unwatchNightLight(effect.hostId, effect.callbackRef);
          break;
        case ScriptSideEffectKind::CompositorSubscribe:
          api.invokeCompositorSubscribe(
              effect.hostId, effect.callbackRef, effect.compositorEvents,
              [sink, target](std::string_view name, std::shared_ptr<const nlohmann::json> data) {
                return sink(CompositorEvent{.target = target, .name = std::string(name), .data = std::move(data)});
              }
          );
          break;
        case ScriptSideEffectKind::CompositorUnsubscribe:
          api.invokeCompositorUnsubscribe(effect.hostId, effect.callbackRef);
          break;
        case ScriptSideEffectKind::NightLightTemperature:
          api.invokeNightLightTemperature(
              effect.hostId, effect.number.has_value() ? std::optional(static_cast<int>(*effect.number)) : std::nullopt
          );
          break;
        }
      }
    }

  } // namespace

  struct ScriptRuntime::State : public std::enable_shared_from_this<ScriptRuntime::State> {
    explicit State(
        std::string name, ScriptSettings widgetSettings, ScriptApiContext& api, std::filesystem::path dir,
        HttpClient* httpClientPtr, ClipboardService* clipboardService, TogglePanelCallback panelToggleCallback
    )
        : runtimeName(std::move(name)), settings(std::move(widgetSettings)), scriptApi(api), pluginDir(std::move(dir)),
          httpClient(httpClientPtr), clipboard(clipboardService), togglePanelCallback(std::move(panelToggleCallback)) {}

    mutable std::mutex mutex;
    std::condition_variable stopCv;
    std::string runtimeName;
    ScriptSettings settings;
    ScriptApiContext& scriptApi;
    std::filesystem::path pluginDir;
    HttpClient* httpClient = nullptr;
    const std::uint64_t stateToken = nextStateToken();
    std::deque<ScriptEvent> queue;
    std::unordered_map<SubscriberId, ScriptResultCallback> subscribers;
    std::unique_ptr<LuauHost> host;
    PluginBindingContext bindingContext;
    ClipboardService* clipboard = nullptr;
    TogglePanelCallback togglePanelCallback;
    SubscriberId nextSubscriberId = 1;
    std::uint64_t generation = 0;
    std::chrono::milliseconds updateInterval{250};
    std::chrono::steady_clock::time_point lastUpdateAccepted;
    ScriptHealth health;
    // Modules already published to subscribers; a fresh host resets it to 0.
    std::size_t reportedModuleCount = 0;
    ScriptResult replayState;
    bool replayStateReady = false;
    bool scheduled = false;
    bool stopping = false;
    bool stopped = false;
    bool updateQueued = false;
    bool updateRunning = false;
    // Set once the first load finished.
    std::optional<ScriptHandlers> handlers;
    // Shell config paths the current load read via platform.getSetting. Written on the
    // worker thread, read on the main thread when the config snapshot changes.
    std::unordered_set<std::string> settingDependencies;
    // Last loaded source, so a getSetting dependency change can reload the script in place.
    std::string lastChunkName;
    std::string lastSource;
    std::uint64_t configListenerId = 0;

    // A shell config value this runtime read via getSetting changed: call onConfigChanged
    // when the script defines it, otherwise re-run the script from its last source.
    void onConfigSnapshotChanged(
        const std::shared_ptr<const toml::table>& previous, const std::shared_ptr<const toml::table>& current
    ) {
      ScriptEventPayload event;
      {
        std::scoped_lock lock(mutex);
        if (stopping || stopped) {
          return;
        }
        const bool changed = std::ranges::any_of(settingDependencies, [&](const std::string& path) {
          return !configValueEqual(previous.get(), current.get(), path);
        });
        if (!changed) {
          return;
        }
        if (handlers.has_value() && handlers->onConfigChanged) {
          event = SettingsChangedEvent{};
        } else {
          if (lastSource.empty()) {
            return;
          }
          event = ReloadEvent{.chunkName = lastChunkName, .source = lastSource, .snapshot = {}};
        }
      }
      kLog.info(
          "plugin {}: shell setting read via getSetting changed, {}", runtimeName,
          std::holds_alternative<ReloadEvent>(event) ? "reloading" : "calling onConfigChanged"
      );
      enqueue(std::move(event));
    }

    SubscriberId subscribe(ScriptResultCallback callback) {
      if (!callback) {
        return 0;
      }
      SubscriberId id = 0;
      ScriptResult replay;
      bool hasReplay = false;
      {
        std::scoped_lock lock(mutex);
        id = nextSubscriberId++;
        subscribers[id] = std::move(callback);
        if (replayStateReady) {
          replay = replayState;
          hasReplay = true;
        }
      }

      if (!hasReplay) {
        return id;
      }

      auto self = shared_from_this();
      DeferredCall::callLater([self, id, replay = std::move(replay)] mutable {
        ScriptResultCallback subscriber;
        {
          std::scoped_lock replayLock(self->mutex);
          if (self->stopped || replay.generation != self->generation) {
            return;
          }
          auto it = self->subscribers.find(id);
          if (it == self->subscribers.end()) {
            return;
          }
          subscriber = it->second;
        }

        subscriber(std::move(replay));
      });

      return id;
    }

    void unsubscribe(SubscriberId id) {
      std::scoped_lock lock(mutex);
      subscribers.erase(id);
    }

    void stop(int exitSignal, ScriptExitReason exitReason) {
      bool shouldSchedule = false;
      {
        std::scoped_lock lock(mutex);
        if (stopped) {
          return;
        }
        if (!stopping) {
          stopping = true;
          queue.clear();
          updateQueued = false;
          subscribers.clear();

          queue.push_back({.generation = generation, .payload = StopEvent{.signal = exitSignal, .reason = exitReason}});
          if (!scheduled) {
            scheduled = true;
            shouldSchedule = true;
          }
        }
      }

      if (shouldSchedule) {
        auto self = shared_from_this();
        ScriptWorkerPool::instance().post([self] { self->drain(); });
      }

      std::unique_lock lock(mutex);
      stopCv.wait(lock, [this] { return stopped; });
    }

    bool enqueue(ScriptEventPayload event) {
      bool shouldSchedule = false;
      {
        std::scoped_lock lock(mutex);
        if (stopped || stopping) {
          return false;
        }
        const bool reload = std::holds_alternative<ReloadEvent>(event);
        const bool update = std::holds_alternative<UpdateEvent>(event);
        const bool soundLoadResult = std::holds_alternative<SoundLoadResultEvent>(event);
        const auto* call = std::get_if<CallEvent>(&event);
        if (health.unhealthy() && !reload && !soundLoadResult) {
          return false;
        }

        // Supersede an already-queued coalescing call on the same stream
        // with the newer payload instead of appending. Bounds the queue to a
        // single pending event per stream (e.g. onAudioSpectrum at 60Hz), so a
        // slow script can never accumulate stale spectrum frames, and callbacks
        // sharing a stream stay in true order: the newest state wins.
        if (call != nullptr && call->coalesceKey.has_value()) {
          const auto existing = std::ranges::find_if(queue, [call](const auto& queued) {
            const auto* queuedCall = std::get_if<CallEvent>(&queued.payload);
            return queuedCall != nullptr && queuedCall->coalesceKey == call->coalesceKey;
          });
          if (existing != queue.end()) {
            existing->payload = std::move(event);
            return true;
          }
        }

        if (update) {
          const auto now = std::chrono::steady_clock::now();
          if (updateQueued || updateRunning) {
            return true;
          }
          if (lastUpdateAccepted.time_since_epoch().count() != 0
              && now - lastUpdateAccepted
                  < std::max(updateInterval - std::chrono::milliseconds(5), std::chrono::milliseconds(1))) {
            return true;
          }
          updateQueued = true;
          lastUpdateAccepted = now;
        }

        if (queue.size() >= kMaxQueuedEvents && !soundLoadResult) {
          if (update) {
            updateQueued = false;
            return false;
          }
          if (call != nullptr && call->droppable) {
            return false;
          }
          const auto droppable = std::ranges::find_if(queue, [](const auto& queued) {
            const auto* queuedCall = std::get_if<CallEvent>(&queued.payload);
            return std::holds_alternative<UpdateEvent>(queued.payload)
                || (queuedCall != nullptr && queuedCall->droppable);
          });
          if (droppable == queue.end()) {
            return false;
          }
          if (std::holds_alternative<UpdateEvent>(droppable->payload)) {
            updateQueued = false;
          }
          queue.erase(droppable);
        }

        if (reload) {
          ++generation;
          queue.clear();
          updateQueued = false;
          updateRunning = false;
          lastUpdateAccepted = {};
          replayState = {};
          replayStateReady = false;
          health.reset();
        }

        queue.push_back({.generation = generation, .payload = std::move(event)});
        if (!scheduled) {
          scheduled = true;
          shouldSchedule = true;
        }
      }

      if (shouldSchedule) {
        auto self = shared_from_this();
        ScriptWorkerPool::instance().post([self] { self->drain(); });
      }
      return true;
    }

    // Queues events for this runtime without keeping it alive.
    ScriptEventSink eventSink() {
      return [weak = weak_from_this()](ScriptEventPayload event) {
        const auto state = weak.lock();
        return state == nullptr || state->enqueue(std::move(event));
      };
    }

    void drain() {
      for (;;) {
        ScriptEvent event;
        {
          std::scoped_lock lock(mutex);
          if (queue.empty() || stopped) {
            scheduled = false;
            return;
          }
          event = std::move(queue.front());
          queue.pop_front();
          if (std::holds_alternative<UpdateEvent>(event.payload)) {
            updateQueued = false;
            updateRunning = true;
          }
        }

        auto result = processEvent(event);

        if (std::holds_alternative<StopEvent>(event.payload)) {
          {
            std::scoped_lock lock(mutex);
            queue.clear();
            stopped = true;
            scheduled = false;
          }
          stopCv.notify_all();
          return;
        }

        if (std::holds_alternative<UpdateEvent>(event.payload)) {
          std::scoped_lock lock(mutex);
          updateRunning = false;
        }

        if (result.has_value()) {
          postResult(std::move(*result));
        }
      }
    }

    std::optional<ScriptResult> processEvent(const ScriptEvent& event) {
      const std::uint64_t eventGeneration = event.generation;
      // Calls a pending platform.* callback. A stale one (reloaded host) or one that is no longer registered is
      // skipped.
      const auto callback = [&]<typename Module>(
                                const ScriptCallbackTarget& target, std::string_view name, Module PlatformApi::* module,
                                bool (Module::*registered)(int) const, auto call, const auto&... args
                            ) -> std::optional<ScriptResult> {
        if (host == nullptr || target.hostId != host->context().hostId) {
          return std::nullopt;
        }
        Module& api = host->platform().*module;
        if (!(api.*registered)(target.callbackRef)) {
          return std::nullopt;
        }
        bindingContext.beginCallback();
        const bool ok = (api.*call)(target.callbackRef, args..., kCallBudget);
        return collectResult(eventGeneration, name, ok);
      };
      const auto global = [&](const std::string& name, const ScriptArgs& args) -> std::optional<ScriptResult> {
        if (host == nullptr || !host->hasGlobal(name.c_str())) {
          return std::nullopt;
        }
        const bool ok = host->callGlobalWithArgsAndBudget(name.c_str(), args, kCallBudget);
        return collectResult(eventGeneration, name, ok);
      };

      return std::visit(
          Overloaded{
              [&](const ReloadEvent& e) -> std::optional<ScriptResult> { return processLoad(e, eventGeneration); },
              [&](const StopEvent& e) -> std::optional<ScriptResult> {
                teardownHost(e.signal, e.reason);
                return std::nullopt;
              },
              [&](const UpdateEvent& e) {
                bindingContext.beginCall(e.snapshot);
                return global("update", {});
              },
              [&](const CallEvent& e) {
                bindingContext.beginCall(e.snapshot);
                return global(e.functionName, e.args);
              },
              [&](const NotificationActionEvent& e) {
                bindingContext.beginCallback();
                bindingContext.snapshot.activationToken = e.activationToken;
                return global(e.functionName, e.args);
              },
              [&](const SettingsChangedEvent& e) -> std::optional<ScriptResult> {
                if (host == nullptr) {
                  return std::nullopt;
                }
                // Swap the live snapshot first, so getConfig() returns the new values
                // both inside onConfigChanged and on the next update().
                if (e.newSettings.has_value()) {
                  settings = *e.newSettings;
                }
                if (!host->hasGlobal("onConfigChanged")) {
                  return std::nullopt;
                }
                bindingContext.beginCall(e.snapshot);
                return global("onConfigChanged", {});
              },
              [&](const CommandResultEvent& e) {
                return callback(
                    e.target, "async command callback", &PlatformApi::process, &ProcessApi::hasCommandCallback,
                    &ProcessApi::callCommandCallback, e.result
                );
              },
              [&](const FileResultEvent& e) {
                return callback(
                    e.target, "async file callback", &PlatformApi::files, &FilesApi::hasReadCallback,
                    &FilesApi::callReadCallback, e.ok, e.data, e.error
                );
              },
              [&](const ProcessMatchResultEvent& e) {
                return callback(
                    e.target, "process match callback", &PlatformApi::process, &ProcessApi::hasMatchCallback,
                    &ProcessApi::callMatchCallback, e.matched
                );
              },
              [&](const HttpResultEvent& e) {
                if (e.isDownload) {
                  return callback(
                      e.target, "http callback", &PlatformApi::http, &HttpApi::hasCallback,
                      &HttpApi::callDownloadCallback, e.ok
                  );
                }
                return callback(
                    e.target, "http callback", &PlatformApi::http, &HttpApi::hasCallback,
                    &HttpApi::callResponseCallback, e.ok, e.status, e.body
                );
              },
              [&](const SoundLoadResultEvent& e) {
                return callback(
                    e.target, "sound load callback", &PlatformApi::sound, &SoundApi::hasLoadCallback,
                    &SoundApi::callLoadCallback, e.ok, e.error
                );
              },
              [&](const ColorPickerResultEvent& e) {
                return callback(
                    e.target, "color picker callback", &PlatformApi::color, &ColorApi::hasPickerCallback,
                    &ColorApi::callPickerCallback, e.color
                );
              },
              [&](const UmbrielActionResultEvent& e) {
                return callback(
                    e.target, "umbriel action callback", &PlatformApi::compositor, &CompositorApi::hasActionCallback,
                    &CompositorApi::callActionCallback, e.error
                );
              },
              [&](const StateWatchEvent& e) {
                return callback(
                    {.hostId = host != nullptr ? host->context().hostId : 0, .callbackRef = e.callbackRef},
                    "state watch callback", &PlatformApi::state, &StateApi::hasWatchCallback,
                    &StateApi::callWatchCallback, e.json
                );
              },
              [&](const IdleWatchEvent& e) {
                return callback(
                    e.target, "idle watch callback", &PlatformApi::idle, &IdleApi::hasCallback, &IdleApi::callCallback,
                    e.idle
                );
              },
              [&](const NightLightWatchEvent& e) {
                return callback(
                    e.target, "night light watch callback", &PlatformApi::nightLight, &NightLightApi::hasCallback,
                    &NightLightApi::callCallback, e.state
                );
              },
              [&](const CompositorEvent& e) {
                return callback(
                    e.target, "compositor event callback", &PlatformApi::compositor, &CompositorApi::hasEventCallback,
                    &CompositorApi::callEventCallback, e.name, e.data.get()
                );
              },
              [&](const StreamLineEvent& e) {
                return callback(
                    e.target, "stream callback", &PlatformApi::process, &ProcessApi::hasStreamCallback,
                    &ProcessApi::callStreamCallback, e.line
                );
              },
              [&](const HttpStreamLineEvent& e) {
                return callback(
                    e.target, "http stream callback", &PlatformApi::http, &HttpApi::hasStream,
                    &HttpApi::callStreamLineCallback, e.line
                );
              },
              [&](const HttpStreamClosedEvent& e) {
                return callback(
                    e.target, "http stream close callback", &PlatformApi::http, &HttpApi::hasStream,
                    &HttpApi::callStreamCloseCallback, e.ok, e.status
                );
              },
          },
          event.payload
      );
    }

    ScriptResult processLoad(const ReloadEvent& event, std::uint64_t eventGeneration) {
      teardownHost(0, ScriptExitReason::Reload);
      // The host requires a canonical entry id. Refuse the load loudly here rather than
      // letting the constructor throw on a worker thread.
      if (!isValidPluginEntryId(runtimeName)) {
        kLog.error("refusing to load '{}': not a canonical author/plugin:entry id", runtimeName);
        ScriptResult failed;
        failed.generation = eventGeneration;
        failed.ok = false;
        failed.error = "invalid entry id";
        failed.unhealthy = true;
        return failed;
      }

      reportedModuleCount = 0;
      {
        std::scoped_lock lock(mutex);
        settingDependencies.clear();
      }
      bindingContext.settings = &settings;
      bindingContext.ownerId = runtimeName;
      host = std::make_unique<LuauHost>(scriptApi, bindingContext, runtimeName, pluginDir, httpClient);
      host->platform().settings.setReadRecorder([this](std::string_view path) {
        std::scoped_lock lock(mutex);
        settingDependencies.emplace(path);
      });
      registerPluginBindings(host->context().thread, &bindingContext);

      connectResultHandlers();

      ScriptResult result;
      result.generation = eventGeneration;
      result.callbackName = "load";

      bindingContext.beginCall(event.snapshot);
      if (!host->exec("=ui-prelude", kUiPrelude)) {
        kLog.warn("plugin {}: failed to install ui prelude", runtimeName);
      }
      bool ok = host->loadString(event.chunkName, event.source) && host->run();
      mergeResult(result, collectResult(eventGeneration, "load", ok));
      // A load with no modules must still publish an empty set, so a watcher drops
      // the dependencies of the previous revision.
      result.modulePathsKnown = true;

      if (ok && host->hasGlobal("update")) {
        bindingContext.beginCall(event.snapshot);
        ok = host->callGlobalWithBudget("update", kCallBudget);
        mergeResult(result, collectResult(eventGeneration, "update", ok));
      }

      result.hasOnIpc = host->hasGlobal("onIpc");
      result.hasOnIpcKnown = true;
      const ScriptHandlers defined{
          .onActivate = host->hasGlobal("onActivate"),
          .onConfigChanged = host->hasGlobal("onConfigChanged"),
          .onScroll = host->hasGlobal("onScroll"),
          .onKey = host->hasGlobal("onKey"),
          .update = host->hasGlobal("update"),
      };
      {
        std::scoped_lock lock(mutex);
        handlers = defined;
      }
      return result;
    }

    // Routes what the platform modules finish in the background back into this runtime's queue.
    void connectResultHandlers() {
      PlatformApi& api = host->platform();
      const ScriptEventSink sink = eventSink();
      api.state.setWatchHandler([sink, pluginId = host->context().pluginId,
                                 token = stateToken](const std::string& key, int callbackRef) {
        PluginStateStore::instance().watch(pluginId, key, token, [sink, callbackRef](const std::string& json) {
          (void)sink(StateWatchEvent{.callbackRef = callbackRef, .json = json});
        });
      });
      api.process.setCommandResultHandler([sink](std::uint64_t hostId, int callbackRef, process::RunResult result) {
        (void)sink(CommandResultEvent{.target = {hostId, callbackRef}, .result = std::move(result)});
      });
      api.files.setReadResultHandler(
          [sink](std::uint64_t hostId, int callbackRef, bool ok, std::string data, std::string error) {
            (void)sink(
                FileResultEvent{
                    .target = {hostId, callbackRef}, .ok = ok, .data = std::move(data), .error = std::move(error)
                }
            );
          }
      );
      api.process.setMatchResultHandler([sink](std::uint64_t hostId, int callbackRef, bool matched) {
        (void)sink(ProcessMatchResultEvent{.target = {hostId, callbackRef}, .matched = matched});
      });
      api.http.setResultHandler(
          [sink](std::uint64_t hostId, int callbackRef, bool ok, int status, std::string body, bool isDownload) {
            (void)sink(
                HttpResultEvent{
                    .target = {hostId, callbackRef},
                    .ok = ok,
                    .status = status,
                    .body = std::move(body),
                    .isDownload = isDownload,
                }
            );
          }
      );
      api.color.setPickerResultHandler([sink](std::uint64_t hostId, int callbackRef, std::optional<std::string> color) {
        (void)sink(ColorPickerResultEvent{.target = {hostId, callbackRef}, .color = std::move(color)});
      });
      api.compositor.setActionResultHandler(
          [sink](std::uint64_t hostId, int callbackRef, std::optional<std::string> error) {
            (void)sink(UmbrielActionResultEvent{.target = {hostId, callbackRef}, .error = std::move(error)});
          }
      );
      api.process.setStreamLineHandler([sink](std::uint64_t hostId, int callbackRef, std::string line) {
        (void)sink(StreamLineEvent{.target = {hostId, callbackRef}, .line = std::move(line)});
      });
      api.http.setStreamEventHandler(
          [sink](std::uint64_t hostId, int streamKey, bool closed, std::string line, bool ok, int status) {
            const ScriptCallbackTarget target{.hostId = hostId, .callbackRef = streamKey};
            if (closed) {
              (void)sink(HttpStreamClosedEvent{.target = target, .ok = ok, .status = status});
            } else {
              (void)sink(HttpStreamLineEvent{.target = target, .line = std::move(line)});
            }
          }
      );
    }

    void teardownHost(int signal, ScriptExitReason exitReason) {
      // Prevent old or newly registered watchers from outliving this VM.
      PluginStateStore::instance().removeWatchers(stateToken);
      if (host != nullptr && host->hasGlobal("onExit")) {
        bindingContext.beginCallback();
        const char* reason = "reload";
        switch (exitReason) {
        case ScriptExitReason::Reload:
          break;
        case ScriptExitReason::Disable:
          reason = "disable";
          break;
        case ScriptExitReason::Uninstall:
          reason = "uninstall";
          break;
        case ScriptExitReason::Shutdown:
          reason = "shutdown";
          break;
        }
        const ScriptArgs args{static_cast<double>(signal), std::string(reason)};
        host->callGlobalWithArgsAndBudget("onExit", args, kCallBudget);
      }
      PluginStateStore::instance().removeWatchers(stateToken);
      host.reset();
    }

    ScriptResult collectResult(std::uint64_t eventGeneration, std::string_view callbackName, bool ok) {
      ScriptResult result;
      result.generation = eventGeneration;
      result.callbackName = std::string(callbackName);
      result.ok = ok;
      result.timedOut = host->context().calls.lastCallTimedOut();
      result.patch = bindingContext.patch;
      result.sideEffects = bindingContext.sideEffects;
      result.contextMenuRequest = bindingContext.contextMenuRequest;
      if (!ok) {
        // The VM's own message names the failing chunk and line, which for a bad
        // require() is the whole diagnosis.
        result.error = "script callback failed";
        if (result.timedOut) {
          result.error = "script callback exceeded its CPU budget";
        } else if (!host->context().calls.lastError().empty()) {
          result.error = host->context().calls.lastError();
        }
      }

      // require() can pull in a module from any callback, not just the load chunk,
      // so the dependency set is republished whenever it grows.
      if (host->loadedModuleCount() != reportedModuleCount) {
        reportedModuleCount = host->loadedModuleCount();
        result.modulePathsKnown = true;
        result.modulePaths = host->loadedModulePaths();
      }

      if (result.patch.updateIntervalMs.has_value()) {
        std::scoped_lock lock(mutex);
        updateInterval = std::chrono::milliseconds(*result.patch.updateIntervalMs);
      }

      updateHealth(result);
      return result;
    }

    // Once the verdict trips, enqueue() drops further events until reload and the user is
    // notified once.
    void updateHealth(ScriptResult& result) {
      std::optional<ScriptHealth::Failure> failure;
      {
        std::scoped_lock lock(mutex);
        failure = health.record(result.ok, result.timedOut, std::chrono::steady_clock::now());
        result.unhealthy = health.unhealthy();
      }

      if (failure.has_value()) {
        notifyUnhealthy(*failure);
      }
    }

    // Surface the auto-disable to the user. Runs on the main thread (notify is not
    // worker-thread safe); fired once per unhealthy episode.
    void notifyUnhealthy(ScriptHealth::Failure failure) {
      DeferredCall::callLater([name = runtimeName, failure] {
        const char* bodyKey = failure == ScriptHealth::Failure::Timeouts ? "plugins.auto-disabled.body-timeouts"
                                                                         : "plugins.auto-disabled.body-errors";
        notify::error("Pollen Desktop", i18n::tr("plugins.auto-disabled.title"), i18n::tr(bodyKey, "plugin", name));
      });
    }

    void postResult(ScriptResult result) {
      auto self = shared_from_this();
      DeferredCall::callLater([self, result = std::move(result)] mutable { self->deliverResult(std::move(result)); });
    }

    void deliverResult(ScriptResult result) {
      std::vector<ScriptResultCallback> callbacks;
      {
        std::scoped_lock lock(mutex);
        if (result.generation != generation || stopped) {
          return;
        }

        if (replayState.generation != generation) {
          replayState = {};
          replayState.generation = generation;
        }

        mergePatch(replayState.patch, result.patch);
        replayState.hasOnIpcKnown = result.hasOnIpcKnown || replayState.hasOnIpcKnown;
        if (result.hasOnIpcKnown) {
          replayState.hasOnIpc = result.hasOnIpc;
        }
        if (result.modulePathsKnown) {
          replayState.modulePathsKnown = true;
          replayState.modulePaths = result.modulePaths;
        }
        replayState.unhealthy = result.unhealthy;
        replayState.ok = replayState.ok && result.ok;
        replayState.timedOut = replayState.timedOut || result.timedOut;
        replayState.error = result.error;
        replayState.callbackName = result.callbackName;
        replayState.sideEffects.clear();
        replayStateReady = !replayState.patch.empty() || replayState.hasOnIpcKnown || replayState.modulePathsKnown;

        callbacks.reserve(subscribers.size());
        std::ranges::copy(subscribers | std::views::values, std::back_inserter(callbacks));
      }

      if (!result.sideEffects.empty()) {
        applySideEffects(result.sideEffects, scriptApi, clipboard, togglePanelCallback, eventSink());
      }
      result.copiedToClipboard =
          std::ranges::contains(result.sideEffects, ScriptSideEffectKind::CopyToClipboard, &ScriptSideEffect::kind);
      result.sideEffects.clear();

      for (auto& callback : callbacks) {
        callback(result);
      }
    }
  };

  ScriptRuntime::ScriptRuntime(
      std::string runtimeName, ScriptSettings settings, ScriptApiContext& api, std::filesystem::path pluginDir,
      HttpClient* httpClient, ClipboardService* clipboard, TogglePanelCallback togglePanelCallback
  )
      : m_state(
            std::make_shared<State>(
                std::move(runtimeName), std::move(settings), api, std::move(pluginDir), httpClient, clipboard,
                std::move(togglePanelCallback)
            )
        ) {
    std::weak_ptr<State> weak = m_state;
    m_state->configListenerId = api.addConfigSnapshotListener(
        [weak](const std::shared_ptr<const toml::table>& previous, const std::shared_ptr<const toml::table>& current) {
          if (auto state = weak.lock()) {
            state->onConfigSnapshotChanged(previous, current);
          }
        }
    );
  }

  ScriptRuntime::~ScriptRuntime() {
    m_state->scriptApi.removeConfigSnapshotListener(m_state->configListenerId);
    stop();
  }

  ScriptRuntime::SubscriberId ScriptRuntime::subscribe(ScriptResultCallback callback) {
    return m_state->subscribe(std::move(callback));
  }

  void ScriptRuntime::unsubscribe(SubscriberId id) { m_state->unsubscribe(id); }

  void ScriptRuntime::stop(ScriptExitReason exitReason) {
    const int signal = g_shutdownSignal.load(std::memory_order_relaxed);
    if (signal != 0) {
      exitReason = ScriptExitReason::Shutdown;
    } else if (exitReason == ScriptExitReason::Reload) {
      exitReason = pluginExitReasonFor(m_state->runtimeName).value_or(ScriptExitReason::Reload);
    }
    m_state->stop(signal, exitReason);
  }

  void ScriptRuntime::setShutdownSignal(int signal) noexcept {
    g_shutdownSignal.store(signal, std::memory_order_relaxed);
  }

  void ScriptRuntime::start(std::string chunkName, std::string source, ScriptSnapshot snapshot) {
    reload(std::move(chunkName), std::move(source), std::move(snapshot));
  }

  void ScriptRuntime::reload(std::string chunkName, std::string source, ScriptSnapshot snapshot) {
    {
      std::scoped_lock lock(m_state->mutex);
      m_state->lastChunkName = chunkName;
      m_state->lastSource = source;
    }
    m_state->enqueue(
        ReloadEvent{.chunkName = std::move(chunkName), .source = std::move(source), .snapshot = std::move(snapshot)}
    );
  }

  bool ScriptRuntime::enqueueUpdate(ScriptSnapshot snapshot) {
    return m_state->enqueue(UpdateEvent{.snapshot = std::move(snapshot)});
  }

  bool ScriptRuntime::enqueueCall(std::string functionName, ScriptSnapshot snapshot) {
    return enqueueCallArgs(std::move(functionName), {}, std::move(snapshot));
  }

  bool ScriptRuntime::enqueueCallArgs(
      std::string functionName, ScriptArgs args, ScriptSnapshot snapshot, ScriptCallOptions options
  ) {
    std::optional<std::string> coalesceKey;
    if (options.coalesce) {
      coalesceKey = options.coalesceKey.empty() ? functionName : std::move(options.coalesceKey);
    }
    return m_state->enqueue(
        CallEvent{
            .functionName = std::move(functionName),
            .args = std::move(args),
            .snapshot = std::move(snapshot),
            .coalesceKey = std::move(coalesceKey),
            .droppable = options.droppable,
        }
    );
  }

  bool ScriptRuntime::enqueueCallBool(std::string functionName, bool value, ScriptSnapshot snapshot) {
    // Hover-style state echoes: a queue-full drop only loses an edge the next
    // event supersedes anyway.
    return enqueueCallArgs(std::move(functionName), {value}, std::move(snapshot), {.droppable = true});
  }

  bool ScriptRuntime::enqueueCallStrings(
      std::string functionName, std::string first, std::string second, ScriptSnapshot snapshot, bool coalesce,
      std::string coalesceKey
  ) {
    return enqueueCallArgs(
        std::move(functionName), {std::move(first), std::move(second)}, std::move(snapshot),
        {.coalesce = coalesce, .coalesceKey = std::move(coalesceKey)}
    );
  }

  bool ScriptRuntime::enqueueSettingsChanged(ScriptSettings newSettings, ScriptSnapshot snapshot) {
    return m_state->enqueue(
        SettingsChangedEvent{.newSettings = std::move(newSettings), .snapshot = std::move(snapshot)}
    );
  }

  bool ScriptRuntime::hasOnActivate() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->handlers.has_value() && m_state->handlers->onActivate;
  }

  bool ScriptRuntime::hasOnConfigChanged() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->handlers.has_value() && m_state->handlers->onConfigChanged;
  }

  bool ScriptRuntime::hasOnScroll() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->handlers.has_value() && m_state->handlers->onScroll;
  }

  bool ScriptRuntime::hasOnKey() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->handlers.has_value() && m_state->handlers->onKey;
  }

  bool ScriptRuntime::loadedWithoutUpdate() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->handlers.has_value() && !m_state->handlers->update;
  }

  bool ScriptRuntime::unhealthy() const {
    std::scoped_lock lock(m_state->mutex);
    return m_state->health.unhealthy();
  }

} // namespace scripting
