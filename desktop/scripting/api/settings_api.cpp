#include "scripting/api/settings_api.h"

#include "core/log.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

namespace scripting {

  namespace {
    constexpr Logger kLog("luau");

    // Any effective shell config value by dotted path. Array indices in the path are zero-based.
    int luau_getSetting(lua_State* L) {
      boundOwner<SettingsApi>(L).pushSetting(L, checkString(L, 1));
      return 1;
    }

    // openSettings(): open the settings window at this plugin's own settings. The plugin id comes
    // from the host, so a plugin can only ever open its own page.
    int luau_openSettings(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      context.queue({.kind = ScriptSideEffectKind::OpenPluginSettings, .title = context.pluginId});
      return 0;
    }

    constexpr luaL_Reg kFunctions[] = {{"getConfig", luau_getConfig}, {"openSettings", luau_openSettings}};
    constexpr luaL_Reg kSettingFunctions[] = {{"getSetting", luau_getSetting}};
  } // namespace

  void SettingsApi::bindTo(lua_State* L) {
    bind(L, kFunctions, m_context);
    bind(L, kSettingFunctions, *this);
  }

  void SettingsApi::pushSetting(lua_State* L, std::string_view path) const {
    if (m_readRecorder) {
      m_readRecorder(path);
    }
    const auto snapshot = m_context.shell.configSnapshot();
    if (snapshot == nullptr) {
      lua_pushnil(L);
      return;
    }
    pushConfigSetting(L, *snapshot, path);
    if (lua_isnil(L, -1)) {
      kLog.warn("plugin {}: getSetting('{}') matched no config key", m_context.runtimeName, path);
    }
  }

} // namespace scripting
