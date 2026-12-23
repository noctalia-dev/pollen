#pragma once

#include "scripting/plugin_bindings.h"
#include "scripting/script_api_context.h"
#include "scripting/script_caller.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

struct lua_State;

namespace scripting {

  // What a platform.* module may use of the VM it serves. Lives as long as its LuauHost.
  struct ApiModuleContext {
    ScriptApiContext& shell;
    // Snapshot, patch and queued effects of the running call. Not valid while the host is being destroyed.
    PluginBindingContext& binding;
    // Tags results and effects, so one that belongs to a reloaded host is recognized as stale.
    std::uint64_t hostId;
    std::string runtimeName; // "author/plugin:entry"
    std::string pluginId;    // "author/plugin"
    std::filesystem::path pluginDir;
    ScriptCaller calls;
    lua_State* thread = nullptr; // sandboxed thread that runs the plugin's code

    // Filesystem path resolution: ~ -> $HOME, absolute paths verbatim, otherwise relative
    // to the plugin's own directory. No sandbox: the trust model allows any path.
    std::filesystem::path resolvePath(std::string_view path) const;
    // Queues an effect the main thread applies once the running call returns.
    void queue(ScriptSideEffect effect) { binding.sideEffects.push_back(std::move(effect)); }
  };

} // namespace scripting
