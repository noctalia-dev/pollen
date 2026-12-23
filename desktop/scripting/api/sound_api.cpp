#include "scripting/api/sound_api.h"

#include "core/deferred_call.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <algorithm>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxPendingSoundLoadsPerHost = 8;

    int luau_sound_load(lua_State* L) {
      const std::string_view name = checkString(L, 1);
      if (name.empty()) {
        luaL_argerror(L, 1, "expected a non-empty sound name");
        return 0;
      }

      const std::string_view path = checkString(L, 2);
      if (path.empty()) {
        luaL_argerror(L, 2, "expected a non-empty path");
        return 0;
      }
      luaL_checktype(L, 3, LUA_TFUNCTION);

      auto& api = boundOwner<SoundApi>(L);

      const int callbackRef = lua_ref(L, 3);
      const bool accepted = api.load(std::string(name), path, callbackRef);
      if (!accepted) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, accepted ? 1 : 0);
      return 1;
    }

    int luau_sound_play(lua_State* L) {
      const std::string_view name = checkString(L, 1);
      if (name.empty()) {
        luaL_argerror(L, 1, "expected a non-empty sound name");
        return 0;
      }
      auto& context = boundOwner<ApiModuleContext>(L);
      context.queue({.kind = ScriptSideEffectKind::PlaySound, .title = std::string(name), .hostId = context.hostId});
      return 0;
    }

    constexpr luaL_Reg kLoadFunctions[] = {{"load", luau_sound_load}};
    constexpr luaL_Reg kPlayFunctions[] = {{"play", luau_sound_play}};
  } // namespace

  SoundApi::~SoundApi() {
    if (auto unload = m_context.shell.unloadPluginSoundsHook()) {
      DeferredCall::callLater([unload = std::move(unload), hostId = m_context.hostId] { unload(hostId); });
    }
  }

  void SoundApi::bindTo(lua_State* L) {
    lua_createtable(L, 0, 2);
    bind(L, kLoadFunctions, *this);
    bind(L, kPlayFunctions, m_context);
    lua_setfield(L, -2, "sound");
  }

  bool SoundApi::load(std::string name, std::string_view path, int callbackRef) {
    if (m_loads.size() >= kMaxPendingSoundLoadsPerHost
        || std::ranges::any_of(m_loads, [&name](const auto& pending) { return pending.second == name; })) {
      return false;
    }

    m_loads.emplace(callbackRef, name);
    m_context.queue(
        {.kind = ScriptSideEffectKind::LoadSound,
         .title = std::move(name),
         .body = m_context.resolvePath(path).string(),
         .hostId = m_context.hostId,
         .callbackRef = callbackRef}
    );
    return true;
  }

  bool
  SoundApi::callLoadCallback(int callbackRef, bool ok, const std::string& error, std::chrono::milliseconds budget) {
    lua_State* L = m_context.thread;
    m_loads.erase(callbackRef);
    lua_getref(L, callbackRef);
    lua_unref(L, callbackRef);
    lua_pushboolean(L, ok ? 1 : 0);
    if (ok) {
      lua_pushnil(L);
    } else {
      pushString(L, error);
    }
    return m_context.calls.call(L, "sound load callback", 2, budget);
  }

} // namespace scripting
