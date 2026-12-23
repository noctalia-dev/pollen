#include "scripting/api/platform_api.h"

namespace scripting {

  void PlatformApi::bindTo(lua_State* L) { files.bindTo(L); }

} // namespace scripting
