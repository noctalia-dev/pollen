#include "scripting/api/idle_api.h"

#include "core/deferred_call.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <cmath>
#include <limits>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxIdleWatchesPerHost = 8;
    constexpr double kMaxIdleWatchSeconds = static_cast<double>(std::numeric_limits<std::uint32_t>::max()) / 1000.0;

    // platform.idle.watch(seconds, callback, { ignoreInhibitors = bool }?) -> id
    int luau_idle_watch(lua_State* L) {
      const double seconds = luaL_checknumber(L, 1);
      luaL_checktype(L, 2, LUA_TFUNCTION);
      if (!std::isfinite(seconds) || seconds <= 0.0 || seconds > kMaxIdleWatchSeconds) {
        luaL_error(L, "platform.idle.watch: seconds must be a positive number");
      }
      bool ignoreInhibitors = false;
      if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);
        lua_getfield(L, 3, "ignoreInhibitors");
        if (!lua_isnil(L, -1)) {
          luaL_checktype(L, -1, LUA_TBOOLEAN);
          ignoreInhibitors = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);
      }
      auto& api = boundOwner<IdleApi>(L);
      const int callbackRef = lua_ref(L, 2);
      const auto timeoutMs = static_cast<std::uint32_t>(std::ceil(seconds * 1000.0));
      if (!api.watch(timeoutMs, ignoreInhibitors, callbackRef)) {
        lua_unref(L, callbackRef);
        luaL_error(L, "platform.idle.watch: at most %d watches per entry", static_cast<int>(kMaxIdleWatchesPerHost));
      }
      lua_pushinteger(L, callbackRef);
      return 1;
    }

    // platform.idle.unwatch(id) -> bool (false when the id is not an active watch)
    int luau_idle_unwatch(lua_State* L) {
      const int watchId = luaL_checkinteger(L, 1);
      lua_pushboolean(L, boundOwner<IdleApi>(L).unwatch(watchId) ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {{"watch", luau_idle_watch}, {"unwatch", luau_idle_unwatch}};
  } // namespace

  IdleApi::~IdleApi() {
    if (auto release = m_context.shell.releaseIdleWatchesHook()) {
      DeferredCall::callLater([release = std::move(release), hostId = m_context.hostId] { release(hostId); });
    }
  }

  void IdleApi::bindTo(lua_State* L) { bindTable(L, "idle", kFunctions, *this); }

  bool IdleApi::watch(std::uint32_t timeoutMs, bool ignoreInhibitors, int callbackRef) {
    if (m_watches.size() >= kMaxIdleWatchesPerHost) {
      return false;
    }
    m_watches.add(callbackRef);
    m_context.queue(
        {.kind = ScriptSideEffectKind::IdleWatch,
         .hostId = m_context.hostId,
         .callbackRef = callbackRef,
         .timeoutMs = timeoutMs,
         .flag = ignoreInhibitors}
    );
    return true;
  }

  bool IdleApi::unwatch(int watchId) {
    if (!m_watches.release(m_context.thread, watchId)) {
      return false;
    }
    m_context.queue({.kind = ScriptSideEffectKind::IdleUnwatch, .hostId = m_context.hostId, .callbackRef = watchId});
    return true;
  }

  bool IdleApi::callCallback(int callbackRef, bool idle, std::chrono::milliseconds budget) {
    // Watch callbacks fire repeatedly; the ref lives until unwatch() or the VM closes.
    lua_State* L = m_context.thread;
    lua_getref(L, callbackRef);
    lua_pushboolean(L, idle ? 1 : 0);
    return m_context.calls.call(L, "idle watch callback", 1, budget);
  }

} // namespace scripting
