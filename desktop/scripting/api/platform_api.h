#pragma once

#include "scripting/api/color_api.h"
#include "scripting/api/compositor_api.h"
#include "scripting/api/files_api.h"
#include "scripting/api/http_api.h"
#include "scripting/api/idle_api.h"
#include "scripting/api/night_light_api.h"
#include "scripting/api/process_api.h"
#include "scripting/api/settings_api.h"
#include "scripting/api/sound_api.h"
#include "scripting/api/state_api.h"
#include "scripting/api/system_stats_api.h"
#include "scripting/api/text_api.h"
#include "scripting/api/wallpaper_api.h"

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The modules behind the `platform` global, one per area. Destroying them cancels what they started and releases
  // what they hold in the shell.
  struct PlatformApi {
    PlatformApi(ApiModuleContext& context, HttpClient* httpClient)
        : files(context), process(context), http(context, httpClient), state(context), systemStats(context),
          idle(context), nightLight(context), sound(context), compositor(context), color(context), wallpaper(context),
          settings(context), text(context), m_context(context) {}

    // Creates the `platform` global.
    void install(lua_State* L);

    FilesApi files;
    ProcessApi process;
    HttpApi http;
    StateApi state;
    SystemStatsApi systemStats;
    IdleApi idle;
    NightLightApi nightLight;
    SoundApi sound;
    CompositorApi compositor;
    ColorApi color;
    WallpaperApi wallpaper;
    SettingsApi settings;
    TextApi text;

  private:
    ApiModuleContext& m_context;
  };

} // namespace scripting
