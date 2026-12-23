#pragma once

#include "scripting/plugin_bindings.h"
#include "scripting/runtime/script_event.h"
#include "scripting/script_runtime_types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class HttpClient;
class LuauHost;

namespace scripting {

  class ScriptApiContext;
  class ScriptSettingReads;

  // The optional globals a loaded script defines.
  struct ScriptHandlers {
    bool onActivate = false;
    bool onConfigChanged = false;
    bool onScroll = false;
    bool onKey = false;
    bool update = false;
  };

  // Runs one script's events in its Luau VM and collects what each call produced. Owns the VM and the settings the
  // script sees. Only the runtime's drain task uses it after construction, one event at a time.
  class ScriptExecutor {
  public:
    // Sees the result of every finished call, before the results of a load are merged into one.
    using CallFinished = std::function<void(ScriptResult& result)>;

    // What the platform modules finish in the background is posted to `sink`, from any thread.
    ScriptExecutor(
        std::string runtimeName, ScriptSettings settings, ScriptApiContext& api, std::filesystem::path pluginDir,
        HttpClient* httpClient, const ScriptEventSink& sink, ScriptSettingReads& settingReads, CallFinished callFinished
    );
    ~ScriptExecutor();

    ScriptExecutor(const ScriptExecutor&) = delete;
    ScriptExecutor& operator=(const ScriptExecutor&) = delete;

    // Returns nullopt when the event called nothing: a stale result or a missing handler.
    std::optional<ScriptResult> run(const ScriptEvent& event);
    // Set once the first load finished.
    const std::optional<ScriptHandlers>& handlers() const noexcept { return m_handlers; }

  private:
    ScriptResult load(const ReloadEvent& event, std::uint64_t generation);
    void connectResultHandlers();
    // Runs onExit and closes the VM.
    void teardown(int signal, ScriptExitReason exitReason);
    ScriptResult collectResult(std::uint64_t generation, std::string_view callbackName, bool ok);

    const std::string m_runtimeName;
    ScriptSettings m_settings;
    ScriptApiContext& m_api;
    const std::filesystem::path m_pluginDir;
    HttpClient* const m_httpClient;
    const ScriptEventSink& m_sink;
    ScriptSettingReads& m_settingReads;
    const CallFinished m_callFinished;
    // Tags this runtime's state-store watchers for cleanup.
    const std::uint64_t m_stateToken;
    PluginBindingContext m_binding;
    std::unique_ptr<LuauHost> m_host;
    // Modules already published to subscribers; a fresh host resets it to 0.
    std::size_t m_reportedModuleCount = 0;
    std::optional<ScriptHandlers> m_handlers;
  };

} // namespace scripting
