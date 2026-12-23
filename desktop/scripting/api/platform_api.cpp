#include "scripting/api/platform_api.h"

namespace scripting {

  void PlatformApi::bindTo(lua_State* L) {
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
  }

} // namespace scripting
