#include "scripting/api/night_light_api.h"

#include "config/config_types.h"
#include "core/deferred_call.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <cmath>
#include <limits>
#include <optional>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxNightLightWatchesPerHost = 8;

    void pushNightLightState(lua_State* L, const ScriptNightLightState& state) {
      lua_createtable(L, 0, 10);
      setTableBool(L, "enabled", state.enabled);
      setTableBool(L, "force", state.force);
      setTableBool(L, "active", state.active);
      setTableBool(L, "transitioning", state.transitioning);
      setTableString(L, "phase", state.phase);
      setTableInteger(L, "currentTemperature", state.currentTemperature);
      setTableInteger(L, "targetTemperature", state.targetTemperature);
      setTableInteger(L, "dayTemperature", state.dayTemperature);
      setTableInteger(L, "nightTemperature", state.nightTemperature);
      setTableInteger(L, "temperatureOverride", state.temperatureOverride);
    }

    // platform.nightlight.state() -> table
    int luau_nightlight_state(lua_State* L) {
      pushNightLightState(L, boundOwner<ApiModuleContext>(L).shell.nightLightState());
      return 1;
    }

    // platform.nightlight.setEnabled(enabled)
    int luau_nightlight_setEnabled(lua_State* L) {
      luaL_checktype(L, 1, LUA_TBOOLEAN);
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::NightLightCommand,
           .flag = lua_toboolean(L, 1) != 0,
           .nightLightCommand = ScriptNightLightCommand::SetEnabled}
      );
      return 0;
    }

    int luau_nightlight_toggle(lua_State* L) {
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::NightLightCommand,
           .flag = false,
           .nightLightCommand = ScriptNightLightCommand::Toggle}
      );
      return 0;
    }

    // platform.nightlight.setForce(force)
    int luau_nightlight_setForce(lua_State* L) {
      luaL_checktype(L, 1, LUA_TBOOLEAN);
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::NightLightCommand,
           .flag = lua_toboolean(L, 1) != 0,
           .nightLightCommand = ScriptNightLightCommand::SetForce}
      );
      return 0;
    }

    int luau_nightlight_toggleForce(lua_State* L) {
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::NightLightCommand,
           .flag = false,
           .nightLightCommand = ScriptNightLightCommand::ToggleForce}
      );
      return 0;
    }

    // platform.nightlight.setTemperature(kelvin | nil)
    int luau_nightlight_setTemperature(lua_State* L) {
      std::optional<int> kelvin;
      if (!lua_isnoneornil(L, 1)) {
        const double value =
            lua_type(L, 1) == LUA_TNUMBER ? lua_tonumber(L, 1) : std::numeric_limits<double>::quiet_NaN();
        if (!std::isfinite(value)
            || std::trunc(value) != value
            || value < static_cast<double>(NightLightConfig::kTemperatureMin)
            || value > static_cast<double>(NightLightConfig::kTemperatureMax)) {
          luaL_error(
              L, "platform.nightlight.setTemperature: kelvin must be an integer between %d and %d, or nil",
              static_cast<int>(NightLightConfig::kTemperatureMin), static_cast<int>(NightLightConfig::kTemperatureMax)
          );
        }
        kelvin = static_cast<int>(value);
      }
      auto& context = boundOwner<ApiModuleContext>(L);
      ScriptSideEffect effect{.kind = ScriptSideEffectKind::NightLightTemperature, .hostId = context.hostId};
      if (kelvin.has_value()) {
        effect.number = static_cast<double>(*kelvin);
      }
      context.queue(std::move(effect));
      return 0;
    }

    // platform.nightlight.watch(callback) -> id
    int luau_nightlight_watch(lua_State* L) {
      luaL_checktype(L, 1, LUA_TFUNCTION);
      auto& api = boundOwner<NightLightApi>(L);
      const int callbackRef = lua_ref(L, 1);
      if (!api.watch(callbackRef)) {
        lua_unref(L, callbackRef);
        luaL_error(
            L, "platform.nightlight.watch: at most %d watches per entry", static_cast<int>(kMaxNightLightWatchesPerHost)
        );
      }
      lua_pushinteger(L, callbackRef);
      return 1;
    }

    // platform.nightlight.unwatch(id) -> bool (false when the id is not an active watch)
    int luau_nightlight_unwatch(lua_State* L) {
      const int watchId = luaL_checkinteger(L, 1);
      lua_pushboolean(L, boundOwner<NightLightApi>(L).unwatch(watchId) ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"state", luau_nightlight_state},
        {"setEnabled", luau_nightlight_setEnabled},
        {"toggle", luau_nightlight_toggle},
        {"setForce", luau_nightlight_setForce},
        {"toggleForce", luau_nightlight_toggleForce},
        {"setTemperature", luau_nightlight_setTemperature},
    };
    constexpr luaL_Reg kWatchFunctions[] = {{"watch", luau_nightlight_watch}, {"unwatch", luau_nightlight_unwatch}};
  } // namespace

  NightLightApi::~NightLightApi() {
    m_context.shell.releaseNightLightWatches(m_context.hostId);
    if (auto release = m_context.shell.releaseNightLightTemperatureHook()) {
      DeferredCall::callLater([release = std::move(release), hostId = m_context.hostId] { release(hostId); });
    }
  }

  void NightLightApi::bindTo(lua_State* L) {
    lua_createtable(L, 0, 8);
    bind(L, kFunctions, m_context);
    bind(L, kWatchFunctions, *this);
    lua_setfield(L, -2, "nightlight");
  }

  bool NightLightApi::watch(int callbackRef) {
    if (m_watches.size() >= kMaxNightLightWatchesPerHost) {
      return false;
    }
    m_watches.add(callbackRef);
    m_context.queue(
        {.kind = ScriptSideEffectKind::NightLightWatch, .hostId = m_context.hostId, .callbackRef = callbackRef}
    );
    return true;
  }

  bool NightLightApi::unwatch(int watchId) {
    if (!m_watches.release(m_context.thread, watchId)) {
      return false;
    }
    m_context.queue(
        {.kind = ScriptSideEffectKind::NightLightUnwatch, .hostId = m_context.hostId, .callbackRef = watchId}
    );
    return true;
  }

  bool
  NightLightApi::callCallback(int callbackRef, const ScriptNightLightState& state, std::chrono::milliseconds budget) {
    lua_State* L = m_context.thread;
    lua_getref(L, callbackRef);
    pushNightLightState(L, state);
    return m_context.calls.call(L, "night light watch callback", 1, budget);
  }

} // namespace scripting
