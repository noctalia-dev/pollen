#include "scripting/luau_host.h"

#include "core/log.h"
#include "luacode.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/plugin_id.h"
#include "scripting/ui_handler_table.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <variant>

using namespace scripting;

namespace {
  Logger kLog{"luau"};
  // Field on a module environment's metatable holding the module's own directory.
  // Not reachable through the environment table itself, and the metatable is frozen.
  constexpr const char* kModuleDirKey = "__platform_moduledir";
  // Per-plugin VM heap ceiling. Far above any legitimate plugin's working set, so
  // it only ever trips on a runaway allocation (an unbounded table/string loop).
  constexpr std::size_t kMemoryCeilingBytes = 128 * 1024 * 1024;

  // Luau builds with LUA_USE_LONGJMP=0, so a script error unwinds as a C++ exception
  // and destructors run; a guard is enough to keep host bookkeeping consistent when
  // a Lua C API call throws (the per-VM memory ceiling is the realistic trigger).
  template <typename Fn> class ScopeExit {
  public:
    explicit ScopeExit(Fn fn) : m_fn(std::move(fn)) {}
    ~ScopeExit() { m_fn(); }

    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;

  private:
    Fn m_fn;
  };

  std::atomic<std::uint64_t>& nextHostId() {
    static std::atomic<std::uint64_t> id{1};
    return id;
  }

  void budgetInterrupt(lua_State* L, int /*gc*/) {
    static_cast<ScriptCaller*>(lua_callbacks(L)->userdata)->interruptIfExceeded(L);
  }

} // namespace

void* LuauHost::allocate(void* ud, void* ptr, std::size_t osize, std::size_t nsize) {
  auto* host = static_cast<LuauHost*>(ud);
  if (nsize == 0) {
    std::free(ptr);
    host->m_memUsed -= osize;
    return nullptr;
  }
  if (nsize > osize && host->m_memUsed + (nsize - osize) > kMemoryCeilingBytes) {
    return nullptr; // refuse growth past the ceiling -> catchable LUA_ERRMEM
  }
  void* result = std::realloc(ptr, nsize);
  if (result == nullptr) {
    return nullptr; // realloc failed; old block intact, accounting unchanged
  }
  host->m_memUsed += nsize;
  host->m_memUsed -= osize; // osize == 0 for a fresh allocation
  return result;
}

LuauHost::LuauHost(
    ScriptApiContext& shell, PluginBindingContext& binding, const std::string& runtimeName,
    std::filesystem::path pluginDir, HttpClient* httpClient
)
    : m_context{
          .shell = shell,
          .binding = binding,
          .hostId = nextHostId().fetch_add(1, std::memory_order_relaxed),
          .runtimeName = runtimeName,
          .pluginId = runtimeName.substr(0, runtimeName.find(':')),
          .pluginDir = std::move(pluginDir),
          .calls = ScriptCaller(runtimeName),
      },
      m_platform(m_context, httpClient) {
  // Enforced in every build: a host with a non-canonical id would log anonymously and
  // scope its state store to a bogus plugin. Callers resolve ids from the registry, so
  // this only fires on an internal bug.
  if (!isValidPluginEntryId(runtimeName)) {
    throw std::invalid_argument("LuauHost: invalid entry id '" + runtimeName + "' (expected author/plugin:entry)");
  }

  m_mainState = lua_newstate(&LuauHost::allocate, this);
  lua_callbacks(m_mainState)->userdata = &m_context.calls;
  lua_callbacks(m_mainState)->interrupt = budgetInterrupt;
  luaL_openlibs(m_mainState);
  m_platform.install(m_mainState);
  // Closed over the host: scripts can write globals, so the host must not be reachable through one.
  lua_pushlightuserdata(m_mainState, this);
  lua_pushcclosure(m_mainState, &LuauHost::luauRequire, "require", 1);
  lua_setglobal(m_mainState, "require");
  // Freeze main state's stdlib + globals. The thread we create next inherits
  // reads from this frozen table but gets its own writable globals, so the
  // user script can define `function update()` without touching the parent.
  luaL_sandbox(m_mainState);

  m_context.thread = lua_newthread(m_mainState);
  luaL_sandboxthread(m_context.thread);
  // lua_newthread leaves the thread on the main stack; pin it in the registry
  // so the GC can't collect it, then drop the stack reference.
  (void)lua_ref(m_mainState, -1);
  lua_pop(m_mainState, 1);
}

LuauHost::~LuauHost() {
  // Frees every registry ref with it.
  lua_close(m_mainState);
}

std::vector<std::filesystem::path> LuauHost::loadedModulePaths() const {
  std::vector<std::filesystem::path> paths;
  paths.reserve(m_modulePaths.size());
  for (const auto& path : m_modulePaths) {
    paths.emplace_back(path);
  }
  std::ranges::sort(paths);
  return paths;
}

std::filesystem::path LuauHost::requireBaseDir(lua_State* L) const {
  // Level 1 is the caller of this C function. Its environment is the module env we
  // installed in pushRequiredModule() (or the thread globals, for the entry chunk).
  lua_Debug ar;
  if (lua_getinfo(L, 1, "f", &ar) == 0) {
    return m_context.pluginDir;
  }
  std::filesystem::path base = m_context.pluginDir;
  lua_getfenv(L, -1);
  if (lua_getmetatable(L, -1) != 0) {
    // The metatable is a plain table we own, so this raw-equivalent read cannot
    // re-enter __index.
    lua_getfield(L, -1, kModuleDirKey);
    if (const char* dir = lua_tostring(L, -1); dir != nullptr) {
      base = dir;
    }
    lua_pop(L, 2);
  }
  lua_pop(L, 2);
  return base;
}

int LuauHost::luauRequire(lua_State* L) {
  size_t requestLen = 0;
  const char* request = luaL_checklstring(L, 1, &requestLen);
  auto* host = static_cast<LuauHost*>(lua_tolightuserdata(L, lua_upvalueindex(1)));

  // Scoped so no non-trivial local is alive across the lua_error() longjmp below.
  bool loaded = false;
  {
    std::string error;
    loaded = host->pushRequiredModule(L, std::string_view(request, requestLen), error);
    if (!loaded) {
      pushString(L, error);
    }
  }
  if (!loaded) {
    lua_error(L);
    return 0;
  }
  return 1;
}

bool LuauHost::pushRequiredModule(lua_State* L, std::string_view request, std::string& error) {
  if ((!request.starts_with("./") && !request.starts_with("../"))
      || std::filesystem::path(request).extension() != ".luau") {
    error = "require path must be relative and end in .luau";
    return false;
  }

  std::error_code pathError;
  const std::filesystem::path resolved =
      std::filesystem::absolute(requireBaseDir(L) / request, pathError).lexically_normal();
  if (pathError) {
    error = "require: cannot resolve '" + std::string(request) + "': " + pathError.message();
    return false;
  }
  // Canonical so two spellings of one file (or a symlink and its target) share a
  // cache slot and a single file watch. A path that does not exist has no canonical
  // form, which is the missing-module error below.
  const std::filesystem::path modulePath = std::filesystem::canonical(resolved, pathError);
  if (pathError) {
    error = "require: cannot open '" + resolved.string() + "'";
    return false;
  }
  const std::string moduleKey = modulePath.string();

  if (const auto cached = m_moduleCache.find(moduleKey); cached != m_moduleCache.end()) {
    lua_getref(L, cached->second);
    return true;
  }
  if (const auto cycle = std::ranges::find(m_moduleStack, moduleKey); cycle != m_moduleStack.end()) {
    std::ostringstream chain;
    chain << "circular require: ";
    for (auto it = cycle; it != m_moduleStack.end(); ++it) {
      chain << *it << " -> ";
    }
    chain << moduleKey;
    error = std::move(chain).str();
    return false;
  }

  std::ifstream file(modulePath, std::ios::binary);
  if (!file) {
    error = "require: cannot open '" + moduleKey + "'";
    return false;
  }
  std::ostringstream sourceStream;
  sourceStream << file.rdbuf();
  const std::string source = std::move(sourceStream).str();

  const int initialTop = lua_gettop(L);
  m_moduleStack.emplace_back(moduleKey);
  // Unwinds the cycle-detection stack on every exit path, including the C++ exception
  // a memory-ceiling failure throws out of the Lua C API calls below.
  const ScopeExit popModule([this] { m_moduleStack.pop_back(); });

  size_t bytecodeSize = 0;
  // Owned: the Lua C API calls below can throw the memory-ceiling exception this function
  // documents, and the buffer must not outlive the load in a require chain.
  std::unique_ptr<char, decltype(&std::free)> bytecode(
      luau_compile(source.data(), source.size(), nullptr, &bytecodeSize), &std::free
  );
  if (!bytecode) {
    error = "require: failed to compile '" + moduleKey + "'";
    return false;
  }

  // The restore guard below pushes without growing the stack, and it runs while that
  // exception may be in flight, so reserve what it needs before anything else is on the
  // stack.
  if (!lua_checkstack(L, 8)) {
    error = "require: not enough VM stack to load '" + moduleKey + "'";
    return false;
  }

  // Private globals for the module: writes land here, reads fall through to the
  // shared sandboxed globals, and _G is the module env (see docs/user/plugins/
  // development/entries.mdx). The directory rides on the metatable so require() in any
  // function closed over this env resolves lexically, whenever it runs.
  //
  // Luau only trusts its load-time global/builtin resolution cache when the closure's env
  // is marked safe, and resolves it against the loading thread's globals; installing the
  // module env there and marking it safe gives modules the same fast paths (LOP_GETIMPORT,
  // LOP_FASTCALL*) the entry chunk gets from luaL_sandboxthread, instead of a metatable
  // lookup per global access. A module that names the global _G keeps that table (the env
  // itself) writable and readable under a name the cache can't account for, so it must stay
  // unsafe. Token match, not substring, so e.g. MERGE_GAP doesn't cost a module its fast path.
  const auto namesTheModuleEnv = [](std::string_view src) {
    const auto isIdentifierChar = [](unsigned char c) {
      return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    for (std::size_t at = src.find("_G"); at != std::string_view::npos; at = src.find("_G", at + 1)) {
      const bool startsToken = at == 0 || !isIdentifierChar(static_cast<unsigned char>(src[at - 1]));
      const bool endsToken = at + 2 >= src.size() || !isIdentifierChar(static_cast<unsigned char>(src[at + 2]));
      if (startsToken && endsToken) {
        return true;
      }
    }
    return false;
  };
  const bool envCacheable = !namesTheModuleEnv(source);

  const std::string moduleDir = modulePath.parent_path().string();
  lua_newtable(L);
  lua_pushvalue(L, -1);
  lua_setfield(L, -2, "_G");
  lua_newtable(L);
  lua_pushvalue(L, LUA_GLOBALSINDEX);
  lua_setfield(L, -2, "__index");
  pushString(L, moduleDir);
  lua_setfield(L, -2, kModuleDirKey);
  lua_setreadonly(L, -1, true);
  lua_setmetatable(L, -2);
  if (envCacheable) {
    lua_setsafeenv(L, -1, true);
  }

  const int envIndex = lua_gettop(L);
  lua_pushthread(L);
  lua_pushvalue(L, envIndex);
  lua_setfenv(L, -2); // thread globals = env, for the load
  lua_pop(L, 1);

  int loadResult = 0;
  {
    // Puts the thread globals back on every exit, including the C++ exception a
    // memory-ceiling failure throws out of the loader.
    const ScopeExit restoreThreadGlobals([&] {
      lua_pushthread(L);
      lua_getmetatable(L, envIndex);
      lua_getfield(L, -1, "__index");
      lua_setfenv(L, -3);
      lua_pop(L, 2);
    });
    loadResult = luau_load(L, moduleKey.c_str(), bytecode.get(), bytecodeSize, 0);
    bytecode.reset(); // released as soon as the loader is done; the guards cover a throw
  }
  if (loadResult != 0) {
    const char* message = lua_tostring(L, -1);
    error = message != nullptr ? message : "module compilation failed";
    lua_settop(L, initialTop);
    return false;
  }

  // The loader closes the chunk and its nested functions over the thread globals, which
  // were the module env for the load, so the closure env is already right.
  lua_remove(L, envIndex);

  if (lua_pcall(L, 0, LUA_MULTRET, 0) != 0) {
    const char* message = lua_tostring(L, -1);
    error = message != nullptr ? message : "module execution failed";
    lua_settop(L, initialTop);
    return false;
  }

  const int resultCount = lua_gettop(L) - initialTop;
  if (resultCount != 1 || lua_isnil(L, -1)) {
    lua_settop(L, initialTop);
    error = "require: module '" + moduleKey + "' must return exactly one non-nil value";
    return false;
  }

  // Recorded only once the module is fully loaded, so a failed require never enters
  // the cache or the watch set.
  m_moduleCache.emplace(moduleKey, lua_ref(L, -1));
  m_modulePaths.insert(moduleKey);
  return true;
}

bool LuauHost::loadString(std::string_view chunkName, std::string_view source) {
  size_t bytecodeSize = 0;
  char* bytecode = luau_compile(source.data(), source.size(), nullptr, &bytecodeSize);
  std::string name(chunkName);
  if (!bytecode) {
    m_context.calls.setLastError("failed to compile chunk '" + name + "'");
    kLog.error("plugin {}: luau_compile returned null for chunk '{}'", m_context.runtimeName, name);
    return false;
  }
  int loadResult = luau_load(m_context.thread, name.c_str(), bytecode, bytecodeSize, 0);
  std::free(bytecode);
  if (loadResult != 0) {
    const char* err = lua_tostring(m_context.thread, -1);
    m_context.calls.setLastError(err != nullptr ? err : "");
    kLog.error("plugin {}: luau_load failed for '{}': {}", m_context.runtimeName, name, err ? err : "(no error)");
    lua_pop(m_context.thread, 1);
    return false;
  }
  return true;
}

bool LuauHost::run() { return m_context.calls.call(m_context.thread, "chunk", 0, std::chrono::milliseconds(100)); }

bool LuauHost::pushCallback(const char* name) {
  if (!std::string_view(name).starts_with(kUiHandlerPrefix)) {
    lua_getglobal(m_context.thread, name);
    return lua_isfunction(m_context.thread, -1);
  }
  // A handler of a superseded render is simply absent from the live table, so
  // the click lands on nil and the caller drops it. Only the callback that closes
  // an open session is kept past its render.
  lua_getglobal(m_context.thread, kUiHandlerTable);
  if (!lua_istable(m_context.thread, -1)) {
    return false;
  }
  lua_getfield(m_context.thread, -1, name);
  lua_remove(m_context.thread, -2);
  if (lua_isfunction(m_context.thread, -1)) {
    return true;
  }
  if (!pushSessionCallback(name)) {
    return false;
  }
  lua_remove(m_context.thread, -2);
  return true;
}

bool LuauHost::pushSessionCallback(std::string_view name) {
  for (const UiSession* session : {&m_hoverSession, &m_pointerSession}) {
    if (session->functionRef != 0 && session->closingHandler == name) {
      lua_getref(m_context.thread, session->functionRef);
      return true;
    }
  }
  return false;
}

void LuauHost::trackUiSession(std::string_view name, std::span<const ScriptArg> args) {
  const auto separator = name.rfind('#');
  if (!name.starts_with(kUiHandlerPrefix) || separator == std::string_view::npos) {
    return;
  }
  const std::string node(name.substr(0, separator + 1));
  const std::string_view prop = name.substr(separator + 1);
  if (prop == "onHover") {
    const auto* state = args.empty() ? nullptr : std::get_if<std::string>(&args.front());
    if (state != nullptr && *state == "true") {
      openUiSession(m_hoverSession, std::string(name));
    } else {
      closeUiSession(m_hoverSession);
    }
  } else if (prop == "onPointerMove" || prop == "onPointerDown") {
    // A graph closes with onPointerLeave, a pixel stream with onPointerCancel. No node has both.
    openUiSession(m_pointerSession, node + "onPointerLeave");
    if (m_pointerSession.functionRef == 0) {
      openUiSession(m_pointerSession, node + "onPointerCancel");
    }
  } else if (prop == "onPointerUp" || prop == "onPointerLeave" || prop == "onPointerCancel") {
    closeUiSession(m_pointerSession);
  }
}

void LuauHost::openUiSession(UiSession& session, std::string closingHandler) {
  closeUiSession(session);
  if (pushCallback(closingHandler.c_str())) {
    session = {.closingHandler = std::move(closingHandler), .functionRef = lua_ref(m_context.thread, -1)};
  }
  lua_pop(m_context.thread, 1);
}

void LuauHost::closeUiSession(UiSession& session) {
  if (session.functionRef != 0) {
    lua_unref(m_context.thread, session.functionRef);
  }
  session = {};
}

bool LuauHost::hasGlobal(const char* name) {
  bool exists = pushCallback(name);
  lua_pop(m_context.thread, 1);
  return exists;
}

bool LuauHost::callGlobalWithBudget(const char* name, std::chrono::milliseconds budget) {
  if (!pushCallback(name)) {
    lua_pop(m_context.thread, 1);
    return false;
  }
  return m_context.calls.call(m_context.thread, name, 0, budget);
}

bool LuauHost::callGlobalWithArgsAndBudget(
    const char* name, std::span<const ScriptArg> args, std::chrono::milliseconds budget
) {
  // A closing event goes to the function that saw the session open, even when a later render reused the name for
  // another node.
  const bool closesHover =
      std::string_view(name).ends_with("#onHover") && !args.empty() && args.front() == ScriptArg(std::string("false"));
  const bool closesPointer =
      std::string_view(name).ends_with("#onPointerLeave") || std::string_view(name).ends_with("#onPointerCancel");
  const bool pinned = (closesHover || closesPointer) && pushSessionCallback(name);
  if (!pinned && !pushCallback(name)) {
    lua_pop(m_context.thread, 1);
    return false;
  }
  trackUiSession(name, args);
  for (const auto& arg : args) {
    std::visit(
        [this](const auto& value) {
          using T = std::decay_t<decltype(value)>;
          if constexpr (std::is_same_v<T, bool>) {
            lua_pushboolean(m_context.thread, value ? 1 : 0);
          } else if constexpr (std::is_same_v<T, double>) {
            lua_pushnumber(m_context.thread, value);
          } else {
            pushString(m_context.thread, value);
          }
        },
        arg
    );
  }
  return m_context.calls.call(m_context.thread, name, static_cast<int>(args.size()), budget);
}
