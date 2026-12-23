#include "scripting/runtime/script_executor.h"

#include "core/log.h"
#include "scripting/luau_host.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_state_store.h"
#include "scripting/runtime/script_result_merge.h"
#include "scripting/runtime/script_setting_reads.h"
#include "scripting/ui_prelude.h"

#include <atomic>
#include <chrono>
#include <utility>
#include <variant>

namespace scripting {

  namespace {
    constexpr Logger kLog("script-runtime");

    // Every plugin call shares one CPU ceiling regardless of its event source, spent in
    // worker-thread CPU time (see threadCpuTime() in script_caller.cpp).
    constexpr auto kCallBudget = std::chrono::milliseconds(25);

    std::uint64_t nextStateToken() {
      static std::atomic<std::uint64_t> counter{1};
      return counter.fetch_add(1, std::memory_order_relaxed);
    }

    template <typename... Handlers> struct Overloaded : Handlers... {
      using Handlers::operator()...;
    };
  } // namespace

  ScriptExecutor::ScriptExecutor(
      std::string runtimeName, ScriptSettings settings, ScriptApiContext& api, std::filesystem::path pluginDir,
      HttpClient* httpClient, const ScriptEventSink& sink, ScriptSettingReads& settingReads, CallFinished callFinished
  )
      : m_runtimeName(std::move(runtimeName)), m_settings(std::move(settings)), m_api(api),
        m_pluginDir(std::move(pluginDir)), m_httpClient(httpClient), m_sink(sink), m_settingReads(settingReads),
        m_callFinished(std::move(callFinished)), m_stateToken(nextStateToken()) {
    m_binding.settings = &m_settings;
    m_binding.ownerId = m_runtimeName;
  }

  ScriptExecutor::~ScriptExecutor() = default;

  std::optional<ScriptResult> ScriptExecutor::run(const ScriptEvent& event) {
    // Calls a pending platform.* callback. A stale one (reloaded host) or one that is no longer registered is
    // skipped.
    const auto callback = [&]<typename Module>(
                              const ScriptCallbackTarget& target, std::string_view name, Module PlatformApi::* module,
                              bool (Module::*registered)(int) const, auto call, const auto&... args
                          ) -> std::optional<ScriptResult> {
      if (m_host == nullptr || target.hostId != m_host->context().hostId) {
        return std::nullopt;
      }
      Module& api = m_host->platform().*module;
      if (!(api.*registered)(target.callbackRef)) {
        return std::nullopt;
      }
      m_binding.beginCallback();
      const bool ok = (api.*call)(target.callbackRef, args..., kCallBudget);
      return collectResult(event.generation, name, ok);
    };
    const auto global = [&](const std::string& name, const ScriptArgs& args) -> std::optional<ScriptResult> {
      if (m_host == nullptr || !m_host->hasGlobal(name.c_str())) {
        return std::nullopt;
      }
      const bool ok = m_host->callGlobalWithArgsAndBudget(name.c_str(), args, kCallBudget);
      return collectResult(event.generation, name, ok);
    };

    return std::visit(
        Overloaded{
            [&](const ReloadEvent& e) -> std::optional<ScriptResult> { return load(e, event.generation); },
            [&](const StopEvent& e) -> std::optional<ScriptResult> {
              teardown(e.signal, e.reason);
              return std::nullopt;
            },
            [&](const UpdateEvent& e) {
              m_binding.beginCall(e.snapshot);
              return global("update", {});
            },
            [&](const CallEvent& e) -> std::optional<ScriptResult> {
              if (e.session == UiSession::None) {
                m_binding.beginCall(e.snapshot);
                return global(e.functionName, e.args);
              }
              if (m_host == nullptr) {
                return std::nullopt;
              }
              m_binding.beginCall(e.snapshot);
              const auto ok = m_host->callUiSession(e.session, e.functionName, e.args, kCallBudget);
              return ok.has_value() ? std::optional(collectResult(event.generation, e.functionName, *ok))
                                    : std::nullopt;
            },
            [&](const NotificationActionEvent& e) {
              m_binding.beginCallback();
              m_binding.snapshot.activationToken = e.activationToken;
              return global(e.functionName, e.args);
            },
            [&](const SettingsChangedEvent& e) -> std::optional<ScriptResult> {
              if (m_host == nullptr) {
                return std::nullopt;
              }
              // Swap the live snapshot first, so getConfig() returns the new values
              // both inside onConfigChanged and on the next update().
              if (e.newSettings.has_value()) {
                m_settings = *e.newSettings;
              }
              if (!m_host->hasGlobal("onConfigChanged")) {
                return std::nullopt;
              }
              m_binding.beginCallback();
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
                  e.target, "http callback", &PlatformApi::http, &HttpApi::hasCallback, &HttpApi::callResponseCallback,
                  e.ok, e.status, e.body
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
                  e.target, "state watch callback", &PlatformApi::state, &StateApi::hasWatchCallback,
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
            [&](const StreamExitEvent& e) -> std::optional<ScriptResult> {
              if (m_host != nullptr && e.target.hostId == m_host->context().hostId) {
                m_host->platform().process.releaseStreamCallback(e.target.callbackRef);
              }
              return std::nullopt;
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

  ScriptResult ScriptExecutor::load(const ReloadEvent& event, std::uint64_t generation) {
    teardown(0, ScriptExitReason::Reload);
    // The host requires a canonical entry id. Refuse the load loudly here rather than
    // letting the constructor throw on a worker thread.
    if (!isValidPluginEntryId(m_runtimeName)) {
      kLog.error("refusing to load '{}': not a canonical author/plugin:entry id", m_runtimeName);
      ScriptResult failed;
      failed.generation = generation;
      failed.ok = false;
      failed.error = "invalid entry id";
      failed.unhealthy = true;
      return failed;
    }

    m_reportedModuleCount = 0;
    m_settingReads.clear();
    m_host = std::make_unique<LuauHost>(m_api, m_binding, m_runtimeName, m_pluginDir, m_httpClient);
    m_host->platform().settings.setReadRecorder([this](std::string_view path) { m_settingReads.add(path); });
    registerPluginBindings(m_host->context().thread, &m_binding);

    connectResultHandlers();

    ScriptResult result;
    result.generation = generation;
    result.callbackName = "load";

    const auto beginCall = [&] {
      if (event.snapshot.has_value()) {
        m_binding.beginCall(*event.snapshot);
      } else {
        m_binding.beginCallback();
      }
    };
    beginCall();
    if (!m_host->exec("=ui-prelude", kUiPrelude)) {
      kLog.warn("plugin {}: failed to install ui prelude", m_runtimeName);
    }
    bool ok = m_host->loadString(event.chunkName, event.source) && m_host->run();
    mergeResult(result, collectResult(generation, "load", ok));
    // A load with no modules must still publish an empty set, so a watcher drops
    // the dependencies of the previous revision.
    result.modulePathsKnown = true;

    if (ok && m_host->hasGlobal("update")) {
      beginCall();
      ok = m_host->callGlobalWithBudget("update", kCallBudget);
      mergeResult(result, collectResult(generation, "update", ok));
    }

    result.hasOnIpc = m_host->hasGlobal("onIpc");
    result.hasOnIpcKnown = true;
    m_handlers = ScriptHandlers{
        .onActivate = m_host->hasGlobal("onActivate"),
        .onConfigChanged = m_host->hasGlobal("onConfigChanged"),
        .onScroll = m_host->hasGlobal("onScroll"),
        .onKey = m_host->hasGlobal("onKey"),
        .update = m_host->hasGlobal("update"),
    };
    return result;
  }

  void ScriptExecutor::connectResultHandlers() {
    PlatformApi& api = m_host->platform();
    // By value: results may outlive this runtime.
    const ScriptEventSink sink = m_sink;
    api.state.setWatchHandler([sink, hostId = m_host->context().hostId, pluginId = m_host->context().pluginId,
                               token = m_stateToken](const std::string& key, int callbackRef) {
      PluginStateStore::instance().watch(pluginId, key, token, [sink, hostId, callbackRef](const std::string& json) {
        (void)sink(StateWatchEvent{.target = {hostId, callbackRef}, .json = json});
      });
    });
    api.process.setCommandResultHandler([sink](std::uint64_t hostId, int callbackRef, process::RunResult result) {
      (void)sink(CommandResultEvent{.target = {hostId, callbackRef}, .result = std::move(result)});
    });
    api.files.setReadResultHandler([sink](
                                       std::uint64_t hostId, int callbackRef, bool ok, std::string data,
                                       std::string error
                                   ) {
      (void)sink(
          FileResultEvent{.target = {hostId, callbackRef}, .ok = ok, .data = std::move(data), .error = std::move(error)}
      );
    });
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
    api.process.setStreamExitHandler([sink](std::uint64_t hostId, int callbackRef) {
      (void)sink(StreamExitEvent{.target = {hostId, callbackRef}});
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

  void ScriptExecutor::teardown(int signal, ScriptExitReason exitReason) {
    // Prevent old or newly registered watchers from outliving this VM.
    PluginStateStore::instance().removeWatchers(m_stateToken);
    if (m_host != nullptr && m_host->hasGlobal("onExit")) {
      m_binding.beginCallback();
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
      m_host->callGlobalWithArgsAndBudget("onExit", args, kCallBudget);
    }
    PluginStateStore::instance().removeWatchers(m_stateToken);
    m_host.reset();
  }

  ScriptResult ScriptExecutor::collectResult(std::uint64_t generation, std::string_view callbackName, bool ok) {
    ScriptResult result;
    result.generation = generation;
    result.callbackName = std::string(callbackName);
    result.ok = ok;
    result.timedOut = m_host->context().calls.lastCallTimedOut();
    result.patch = m_binding.patch;
    result.sideEffects = m_binding.sideEffects;
    result.contextMenuRequest = m_binding.contextMenuRequest;
    if (!ok) {
      // The VM's own message names the failing chunk and line, which for a bad
      // require() is the whole diagnosis.
      result.error = "script callback failed";
      if (result.timedOut) {
        result.error = "script callback exceeded its CPU budget";
      } else if (!m_host->context().calls.lastError().empty()) {
        result.error = m_host->context().calls.lastError();
      }
    }

    // require() can pull in a module from any callback, not just the load chunk,
    // so the dependency set is republished whenever it grows.
    if (m_host->loadedModuleCount() != m_reportedModuleCount) {
      m_reportedModuleCount = m_host->loadedModuleCount();
      result.modulePathsKnown = true;
      result.modulePaths = m_host->loadedModulePaths();
    }

    m_callFinished(result);
    return result;
  }

} // namespace scripting
