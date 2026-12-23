#include "scripting/api/state_api.h"

#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/plugin_state_store.h"

#include <nlohmann/json.hpp>

namespace scripting {

  namespace {
    int luau_state_set(lua_State* L) {
      const std::string_view key = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const nlohmann::json value = lua_gettop(L) >= 2 ? luaToJson(L, 2) : nlohmann::json(nullptr);
      PluginStateStore::instance().set(context.pluginId, std::string(key), value.dump());
      return 0;
    }

    int luau_state_get(lua_State* L) {
      const std::string_view key = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const auto json = PluginStateStore::instance().get(context.pluginId, std::string(key));
      if (!json.has_value()) {
        lua_pushnil(L);
        return 1;
      }
      try {
        jsonToLua(L, nlohmann::json::parse(*json));
      } catch (const nlohmann::json::exception&) {
        lua_pushnil(L);
      }
      return 1;
    }

    int luau_state_watch(lua_State* L) {
      const std::string_view key = checkString(L, 1);
      luaL_checktype(L, 2, LUA_TFUNCTION);
      auto& api = boundOwner<StateApi>(L);
      const int callbackRef = lua_ref(L, 2);
      api.watch(std::string(key), callbackRef);
      return 0;
    }

    constexpr luaL_Reg kFunctions[] = {{"set", luau_state_set}, {"get", luau_state_get}};
    constexpr luaL_Reg kWatchFunctions[] = {{"watch", luau_state_watch}};
  } // namespace

  void StateApi::bindTo(lua_State* L) {
    lua_createtable(L, 0, 3);
    bind(L, kFunctions, m_context);
    bind(L, kWatchFunctions, *this);
    lua_setfield(L, -2, "state");
  }

  void StateApi::watch(std::string key, int callbackRef) {
    m_watches.add(callbackRef);
    if (m_watchHandler) {
      m_watchHandler(std::move(key), callbackRef);
    }
  }

  bool StateApi::callWatchCallback(int callbackRef, const std::string& json, std::chrono::milliseconds budget) {
    // Watch callbacks fire repeatedly, so the ref lives until the VM closes.
    lua_State* L = m_context.thread;
    lua_getref(L, callbackRef);
    try {
      jsonToLua(L, nlohmann::json::parse(json));
    } catch (const nlohmann::json::exception&) {
      lua_pop(L, 1);
      return false;
    }
    return m_context.calls.call(L, "state watch callback", 1, budget);
  }

} // namespace scripting
