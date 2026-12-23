#include "scripting/api/wallpaper_api.h"

#include "core/deferred_call.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <string>
#include <string_view>

namespace scripting {

  namespace {
    int luau_setWallpaperEnabled(lua_State* L) {
      const std::string_view connector = checkString(L, 1);
      luaL_checktype(L, 2, LUA_TBOOLEAN);
      const bool enabled = lua_toboolean(L, 2) != 0;
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::SetWallpaperEnabled, .title = std::string(connector), .flag = enabled}
      );
      return 0;
    }

    // setWallpaper(path) or setWallpaper(connector, path): apply and persist a
    // wallpaper image. With one argument it targets all outputs.
    int luau_setWallpaper(lua_State* L) {
      std::string connector;
      std::string path;
      if (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) {
        const std::string_view connectorStr = checkString(L, 1);
        const std::string_view pathStr = checkString(L, 2);
        connector = connectorStr;
        path = pathStr;
      } else {
        const std::string_view pathStr = checkString(L, 1);
        path = pathStr;
      }
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::SetWallpaper, .title = std::move(connector), .body = std::move(path)}
      );
      return 0;
    }

    int luau_wallpaperPath(lua_State* L) {
      const std::string_view outputName = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const auto path = context.shell.wallpaperPath(std::string(outputName));
      if (!path.has_value() || path->empty()) {
        lua_pushnil(L);
        return 1;
      }
      pushString(L, *path);
      return 1;
    }

    int luau_setWallpaperMask(lua_State* L) {
      const std::string_view outputName = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      std::string path;
      std::string wallpaperPath;
      if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "path");
        path = context.resolvePath(checkString(L, -1)).string();
        lua_pop(L, 1);
        lua_getfield(L, 2, "wallpaperPath");
        wallpaperPath = checkString(L, -1);
        lua_pop(L, 1);
      }
      context.queue({
          .kind = ScriptSideEffectKind::SetWallpaperMask,
          .title = std::string(outputName),
          .body = std::move(path),
          .extra = std::move(wallpaperPath),
          .hostId = context.hostId,
      });
      return 0;
    }

    int luau_wallpaperDirectory(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const std::string directory = context.shell.wallpaperDirectory();
      if (directory.empty()) {
        lua_pushnil(L);
        return 1;
      }
      pushString(L, directory);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"setWallpaperEnabled", luau_setWallpaperEnabled},
        {"setWallpaper", luau_setWallpaper},
        {"wallpaperPath", luau_wallpaperPath},
        {"setWallpaperMask", luau_setWallpaperMask},
        {"wallpaperDirectory", luau_wallpaperDirectory},
    };
  } // namespace

  WallpaperApi::~WallpaperApi() {
    if (auto clear = m_context.shell.clearWallpaperMasksHook()) {
      DeferredCall::callLater([clear = std::move(clear), hostId = m_context.hostId] { clear(hostId); });
    }
  }

  void WallpaperApi::bindTo(lua_State* L) { bind(L, kFunctions, m_context); }

} // namespace scripting
