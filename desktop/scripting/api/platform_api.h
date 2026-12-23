#pragma once

#include "scripting/api/files_api.h"

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The modules behind the `platform` global, one per area. Destroying them cancels what they started and releases
  // what they hold in the shell.
  struct PlatformApi {
    explicit PlatformApi(ApiModuleContext& context) : files(context) {}

    void bindTo(lua_State* L);

    FilesApi files;
  };

} // namespace scripting
