#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // platform.layer: show, hide, and configure this plugin's [[layer]] entries. Queued.
  void bindLayerApi(lua_State* L, ApiModuleContext& context);

} // namespace scripting
