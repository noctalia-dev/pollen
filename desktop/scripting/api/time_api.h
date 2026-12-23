#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The clock, time formatting and the synced calendar.
  void bindTimeApi(lua_State* L, ApiModuleContext& context);

} // namespace scripting
