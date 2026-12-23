#pragma once

#include "scripting/api/api_module_context.h"
#include "scripting/api/platform_api.h"
#include "scripting/script_arg.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct lua_State;
class HttpClient;

// One plugin entry's Luau VM: its sandbox and memory ceiling, loading scripts and modules, and calling the script's
// globals. The `platform` global lives in PlatformApi.
class LuauHost {
public:
  // `runtimeName` is the canonical full entry id ("author/plugin:entry"). It identifies
  // every log line and scopes the shared state store, so it is required, not settable later.
  // Every script call reads its snapshot from `binding` and queues its effects there. `pluginDir` is the plugin's own
  // directory: relative filesystem and translation paths resolve against it.
  LuauHost(
      scripting::ScriptApiContext& shell, scripting::PluginBindingContext& binding, const std::string& runtimeName,
      std::filesystem::path pluginDir, HttpClient* httpClient
  );
  ~LuauHost();

  LuauHost(const LuauHost&) = delete;
  LuauHost& operator=(const LuauHost&) = delete;

  // Compile and load `source` as a chunk named `chunkName`. The chunk is left
  // on the Lua stack as a callable; call run() to execute it.
  // Returns true on success; on failure the error is logged.
  bool loadString(std::string_view chunkName, std::string_view source);

  // Pop the chunk from loadString() and pcall it with no args / no results.
  bool run();

  // Convenience: loadString + run.
  bool exec(std::string_view chunkName, std::string_view source) { return loadString(chunkName, source) && run(); }
  // Absolute canonical paths of the modules require() has successfully loaded in
  // this VM, in sorted order. Grows as callbacks require lazily, so consumers that
  // watch these files must re-read after every call, not only after load.
  std::vector<std::filesystem::path> loadedModulePaths() const;
  std::size_t loadedModuleCount() const noexcept { return m_modulePaths.size(); }

  bool hasGlobal(const char* name);
  bool callGlobalWithBudget(const char* name, std::chrono::milliseconds budget);
  // Calls a global with an arbitrary argument list; each ScriptArg is pushed as
  // the Luau value it holds, in order.
  bool callGlobalWithArgsAndBudget(
      const char* name, std::span<const scripting::ScriptArg> args, std::chrono::milliseconds budget
  );

  const scripting::ApiModuleContext& context() const noexcept { return m_context; }
  scripting::PlatformApi& platform() noexcept { return m_platform; }

private:
  // lua_Alloc for this VM: realloc-based, but tracks total bytes and refuses any
  // growth past the per-plugin ceiling. A refused growth returns null, which Luau
  // turns into a catchable out-of-memory error, so a runaway allocation fails the
  // offending call instead of OOM-killing the whole process. `ud` is the owning host.
  static void* allocate(void* ud, void* ptr, std::size_t osize, std::size_t nsize);

  static int luauRequire(lua_State* L);
  // Directory the calling chunk's require() paths resolve against: the module dir
  // recorded on the caller's environment metatable, or the plugin dir for the entry
  // chunk. Lexical, so a deferred call from a module keeps that module's directory.
  std::filesystem::path requireBaseDir(lua_State* L) const;
  bool pushRequiredModule(lua_State* L, std::string_view request, std::string& error);
  // Pushes the callback `name` resolves to and reports whether it is callable.
  // Exactly one value is left on the stack either way, so callers pop one.
  bool pushCallback(const char* name);

  // The function-valued handler that closes an open hover or pointer session. A later render can drop the node or give
  // its handler name to another one, but the function that saw the session open is still owed that last call.
  struct UiSession {
    std::string closingHandler;
    int functionRef = 0; // 0 while no session is open
  };
  // Opens or closes the sessions `name` belongs to. Call before running it, with its function already on the stack.
  void trackUiSession(std::string_view name, std::span<const scripting::ScriptArg> args);
  // Pushes the function kept for an open session that `name` closes. Pushes nothing when there is none.
  bool pushSessionCallback(std::string_view name);
  void openUiSession(UiSession& session, std::string closingHandler);
  void closeUiSession(UiSession& session);

  scripting::ApiModuleContext m_context;
  scripting::PlatformApi m_platform;
  // At most one node is hovered and one tracks the pointer.
  UiSession m_hoverSession;
  UiSession m_pointerSession;
  lua_State* m_mainState = nullptr; // main state, frozen by luaL_sandbox
  // ref into the registry, keyed by canonical module path
  std::unordered_map<std::string, int> m_moduleCache;
  // canonical paths currently executing, for cycle detection, innermost last
  std::vector<std::string> m_moduleStack;
  // canonical paths of successfully loaded modules
  std::unordered_set<std::string> m_modulePaths;
  std::size_t m_memUsed = 0; // bytes tracked by allocate(); guarded by the worker-thread serialization
};
