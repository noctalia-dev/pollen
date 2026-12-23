#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // Logging, the update interval, outputs, the clipboard, and opening panels, files and icons.
  void bindShellApi(lua_State* L, ApiModuleContext& context);

} // namespace scripting
