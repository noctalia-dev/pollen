#include "scripting/api/platform_api.h"

#include "lua.h"
#include "lualib.h"
#include "scripting/api/layer_api.h"
#include "scripting/api/media_api.h"
#include "scripting/api/notification_api.h"
#include "scripting/api/shell_api.h"
#include "scripting/api/time_api.h"

namespace scripting {

  void PlatformApi::install(lua_State* L) {
    constexpr luaL_Reg kNoFunctions[] = {{nullptr, nullptr}};
    luaL_register(L, "platform", kNoFunctions);
    files.bindTo(L);
    process.bindTo(L);
    http.bindTo(L);
    state.bindTo(L);
    systemStats.bindTo(L);
    idle.bindTo(L);
    nightLight.bindTo(L);
    sound.bindTo(L);
    compositor.bindTo(L);
    color.bindTo(L);
    wallpaper.bindTo(L);
    settings.bindTo(L);
    text.bindTo(L);
    bindLayerApi(L, m_context);
    bindMediaApi(L, m_context);
    bindNotificationApi(L, m_context);
    bindShellApi(L, m_context);
    bindTimeApi(L, m_context);
    lua_pop(L, 1);
  }

} // namespace scripting
