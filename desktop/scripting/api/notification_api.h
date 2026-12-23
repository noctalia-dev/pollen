#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // Notifications with optional action buttons, and the on-screen display.
  void bindNotificationApi(lua_State* L, ApiModuleContext& context);

} // namespace scripting
