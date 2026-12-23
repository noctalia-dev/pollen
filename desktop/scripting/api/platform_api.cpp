#include "scripting/api/platform_api.h"

namespace scripting {

  void PlatformApi::bindTo(lua_State* L) {
    files.bindTo(L);
    process.bindTo(L);
    http.bindTo(L);
    state.bindTo(L);
  }

} // namespace scripting
