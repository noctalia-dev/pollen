#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The active player and its transport controls, which are queued.
  void bindMediaApi(lua_State* L, ApiModuleContext& context);

} // namespace scripting
