#pragma once

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // Reading and changing the shell wallpaper. Changes are queued, since Wallpaper is not worker-thread safe. Masks are
  // cleared with this module.
  class WallpaperApi {
  public:
    explicit WallpaperApi(ApiModuleContext& context) : m_context(context) {}
    ~WallpaperApi();

    WallpaperApi(const WallpaperApi&) = delete;
    WallpaperApi& operator=(const WallpaperApi&) = delete;

    void bindTo(lua_State* L);

  private:
    ApiModuleContext& m_context;
  };

} // namespace scripting
