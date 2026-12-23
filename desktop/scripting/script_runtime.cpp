#include "scripting/script_runtime.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "scripting/plugin_exit_reason.h"
#include "scripting/runtime/script_event.h"
#include "scripting/runtime/script_executor.h"
#include "scripting/runtime/script_health.h"
#include "scripting/runtime/script_mailbox.h"
#include "scripting/runtime/script_result_feed.h"
#include "scripting/runtime/script_setting_reads.h"
#include "scripting/runtime/script_side_effects.h"
#include "scripting/script_api_context.h"
#include "scripting/script_worker_pool.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <vector>

namespace scripting {
  namespace {
    constexpr Logger kLog("script-runtime");
    std::atomic<int> g_shutdownSignal{0};
  } // namespace

  struct ScriptRuntime::State : public std::enable_shared_from_this<ScriptRuntime::State> {
    explicit State(
        std::string name, ScriptSettings widgetSettings, ScriptApiContext& api, std::filesystem::path dir,
        HttpClient* httpClientPtr, ClipboardService* clipboardService, TogglePanelCallback panelToggleCallback
    )
        : runtimeName(std::move(name)), scriptApi(api), clipboard(clipboardService),
          togglePanelCallback(std::move(panelToggleCallback)),
          executor(
              runtimeName, std::move(widgetSettings), api, std::move(dir), httpClientPtr, sink, settingReads,
              [this](ScriptResult& result) { onCallFinished(result); }
          ) {}

    const std::string runtimeName;
    ScriptApiContext& scriptApi;
    ClipboardService* const clipboard;
    const TogglePanelCallback togglePanelCallback;
    std::uint64_t configListenerId = 0;
    // Queues events for this runtime without keeping it alive. Set right after construction.
    ScriptEventSink sink;
    ScriptSettingReads settingReads;

    // Used by the drain task only.
    ScriptExecutor executor;

    // Guards everything below. Never held while Luau code or a subscriber runs.
    std::mutex mutex;
    std::condition_variable stopCv;
    ScriptMailbox mailbox;
    ScriptResultFeed feed;
    ScriptHealth health;
    // Set once the first load finished.
    std::optional<ScriptHandlers> handlers;
    // Last loaded source, so a getSetting dependency change can reload the script in place.
    std::string lastChunkName;
    std::string lastSource;

    // A shell config value this runtime read via getSetting changed: call onConfigChanged
    // when the script defines it, otherwise re-run the script from its last source.
    void onConfigSnapshotChanged(
        const std::shared_ptr<const toml::table>& previous, const std::shared_ptr<const toml::table>& current
    ) {
      ScriptEventPayload event;
      {
        std::scoped_lock lock(mutex);
        if (!mailbox.accepting() || !settingReads.changedBetween(previous.get(), current.get())) {
          return;
        }
        if (handlers.has_value() && handlers->onConfigChanged) {
          event = SettingsChangedEvent{};
        } else {
          if (lastSource.empty()) {
            return;
          }
          event = ReloadEvent{.chunkName = lastChunkName, .source = lastSource, .snapshot = std::nullopt};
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
      std::optional<ScriptResult> replay;
      {
        std::scoped_lock lock(mutex);
        id = feed.add(std::move(callback));
        if (const ScriptResult* published = feed.replay(); published != nullptr) {
          replay = *published;
        }
      }

      if (!replay.has_value()) {
        return id;
      }

      DeferredCall::callLater([self = shared_from_this(), id, replay = std::move(*replay)] mutable {
        ScriptResultCallback subscriber;
        {
          std::scoped_lock replayLock(self->mutex);
          if (self->mailbox.closed() || replay.generation != self->mailbox.generation()) {
            return;
          }
          subscriber = self->feed.find(id);
        }

        if (subscriber) {
          subscriber(std::move(replay));
        }
      });

      return id;
    }

    void unsubscribe(SubscriberId id) {
      std::scoped_lock lock(mutex);
      feed.remove(id);
    }

    void stop(int exitSignal, ScriptExitReason exitReason) {
      ScriptMailbox::Post posted;
      {
        std::scoped_lock lock(mutex);
        posted = mailbox.postStop({.signal = exitSignal, .reason = exitReason});
        feed.removeAll();
      }
      if (posted == ScriptMailbox::Post::AcceptedNeedsDrain) {
        scheduleDrain();
      }

      std::unique_lock lock(mutex);
      stopCv.wait(lock, [this] { return mailbox.closed(); });
    }

    bool enqueue(ScriptEventPayload event) {
      const bool reload = std::holds_alternative<ReloadEvent>(event);
      ScriptMailbox::Post posted;
      {
        std::scoped_lock lock(mutex);
        if (health.unhealthy() && !reload && !std::holds_alternative<SoundLoadResultEvent>(event)) {
          return false;
        }
        posted = mailbox.post(std::move(event), std::chrono::steady_clock::now());
        if (reload && posted != ScriptMailbox::Post::Refused) {
          feed.resetReplay();
          health.reset();
        }
      }
      if (posted == ScriptMailbox::Post::AcceptedNeedsDrain) {
        scheduleDrain();
      }
      return posted != ScriptMailbox::Post::Refused;
    }

    void scheduleDrain() {
      ScriptWorkerPool::instance().post([self = shared_from_this()] { self->drain(); });
    }

    void drain() {
      for (;;) {
        std::optional<ScriptEvent> event;
        {
          std::scoped_lock lock(mutex);
          event = mailbox.take();
        }
        if (!event.has_value()) {
          return;
        }

        auto result = executor.run(*event);

        if (std::holds_alternative<StopEvent>(event->payload)) {
          {
            std::scoped_lock lock(mutex);
            mailbox.close();
          }
          stopCv.notify_all();
          return;
        }

        if (std::holds_alternative<ReloadEvent>(event->payload)) {
          std::scoped_lock lock(mutex);
          handlers = executor.handlers();
        }

        if (std::holds_alternative<UpdateEvent>(event->payload)) {
          std::scoped_lock lock(mutex);
          mailbox.updateFinished();
        }

        if (result.has_value()) {
          postResult(std::move(*result));
        }
      }
    }

    // Runs on the drain task. Once the health verdict trips, enqueue() drops further events until
    // reload and the user is notified once.
    void onCallFinished(ScriptResult& result) {
      std::optional<ScriptHealth::Failure> failure;
      {
        std::scoped_lock lock(mutex);
        if (result.generation != mailbox.generation()) {
          // A reload was queued while this call ran. The new load starts with a clean record.
          return;
        }
        if (result.patch.updateIntervalMs.has_value()) {
          mailbox.setUpdateInterval(std::chrono::milliseconds(*result.patch.updateIntervalMs));
        }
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
        if (result.generation != mailbox.generation() || mailbox.closed()) {
          return;
        }

        callbacks = feed.publish(result);
      }

      if (!result.sideEffects.empty()) {
        applySideEffects(result.sideEffects, scriptApi, clipboard, togglePanelCallback, sink);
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
    m_state->sink = [weak](ScriptEventPayload event) {
      const auto state = weak.lock();
      return state == nullptr || state->enqueue(std::move(event));
    };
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
            .session = options.session,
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
      std::string coalesceKey, UiSession session
  ) {
    return enqueueCallArgs(
        std::move(functionName), {std::move(first), std::move(second)}, std::move(snapshot),
        {.coalesce = coalesce, .coalesceKey = std::move(coalesceKey), .session = session}
    );
  }

  bool ScriptRuntime::enqueueSettingsChanged(ScriptSettings newSettings) {
    return m_state->enqueue(SettingsChangedEvent{.newSettings = std::move(newSettings)});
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
