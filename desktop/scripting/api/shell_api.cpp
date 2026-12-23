#include "scripting/api/shell_api.h"

#include "icons/icon_resolver.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

namespace scripting {

  namespace {
    int luau_log(lua_State* L) {
      const char* msg = luaL_checkstring(L, 1);
      boundOwner<ApiModuleContext>(L).queue({.kind = ScriptSideEffectKind::Log, .title = msg});
      return 0;
    }

    // Requests how often update() fires.
    int luau_setUpdateInterval(lua_State* L) {
      const int ms = static_cast<int>(luaL_checknumber(L, 1));
      boundOwner<ApiModuleContext>(L).binding.patch.updateIntervalMs = std::max(16, ms);
      return 0;
    }

    int luau_getenv(lua_State* L) {
      const char* name = luaL_checkstring(L, 1);
      const char* val = std::getenv(name);
      if (val) {
        lua_pushstring(L, val);
      } else {
        lua_pushnil(L);
      }
      return 1;
    }

    int luau_outputs(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const auto outputs = context.shell.outputs();
      lua_createtable(L, static_cast<int>(outputs.size()), 0);
      int index = 1;
      for (const auto& out : outputs) {
        lua_createtable(L, 0, 11);
        setTableString(L, "name", out.name);
        setTableString(L, "description", out.description);
        setTableInteger(L, "width", out.width);
        setTableInteger(L, "height", out.height);
        setTableInteger(L, "x", out.x);
        setTableInteger(L, "y", out.y);
        setTableInteger(L, "scale", out.scale);
        setTableInteger(L, "pixelWidth", out.pixelWidth);
        setTableInteger(L, "pixelHeight", out.pixelHeight);
        setTableNumber(L, "scaleFactor", out.scaleFactor);
        setTableBool(L, "focused", out.focused);
        lua_rawseti(L, -2, index++);
      }
      return 1;
    }

    int luau_focusedOutputName(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      std::string name = context.binding.snapshot.focusedOutputName;
      if (name.empty()) {
        // Runs on a script worker: read the main thread's published copy, never live Wayland state.
        name = context.shell.focusedOutputName();
      }
      if (name.empty()) {
        lua_pushnil(L);
      } else {
        pushString(L, name);
      }
      return 1;
    }

    // appIconPath(appIdOrIconName, sizePx?) -> absolute icon file path or nil.
    int luau_appIconPath(lua_State* L) {
      const std::string_view appId = checkString(L, 1);
      const int targetSize = luaL_optinteger(L, 2, 0);
      static thread_local IconResolver resolver;
      const auto path = resolver.resolveAppOrIconName(std::string(appId), targetSize);
      if (path.empty()) {
        lua_pushnil(L);
      } else {
        pushString(L, path);
      }
      return 1;
    }

    // togglePanel("author/plugin:panel"): toggle a host panel by id.
    int luau_togglePanel(lua_State* L) {
      const std::string_view panelId = checkString(L, 1);
      boundOwner<ApiModuleContext>(L).queue({.kind = ScriptSideEffectKind::TogglePanel, .title = std::string(panelId)});
      return 0;
    }

    int luau_openPath(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      if (path.empty()) {
        luaL_error(L, "platform.openPath: path must not be empty");
      }
      // Inside a notification action callback the click's activation token is forwarded.
      auto& context = boundOwner<ApiModuleContext>(L);
      context.queue(
          {.kind = ScriptSideEffectKind::OpenPath,
           .title = context.resolvePath(path).string(),
           .extra = context.binding.snapshot.activationToken}
      );
      return 0;
    }

    int luau_revealPath(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      if (path.empty()) {
        luaL_error(L, "platform.revealPath: path must not be empty");
      }
      auto& context = boundOwner<ApiModuleContext>(L);
      context.queue(
          {.kind = ScriptSideEffectKind::RevealPath,
           .title = context.resolvePath(path).string(),
           .extra = context.binding.snapshot.activationToken}
      );
      return 0;
    }

    int luau_copyToClipboard(lua_State* L) {
      const std::string_view text = checkString(L, 1);
      const std::string_view mimeType = checkString(L, 2);

      const bool ok = !text.empty() && !mimeType.empty();
      if (ok) {
        boundOwner<ApiModuleContext>(L).queue(
            {.kind = ScriptSideEffectKind::CopyToClipboard, .title = std::string(text), .body = std::string(mimeType)}
        );
      }

      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_clipboardText(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      if (const auto text = context.shell.clipboardText(); text.has_value()) {
        pushString(L, *text);
      } else {
        lua_pushnil(L);
      }
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"log", luau_log},
        {"setUpdateInterval", luau_setUpdateInterval},
        {"getenv", luau_getenv},
        {"outputs", luau_outputs},
        {"focusedOutputName", luau_focusedOutputName},
        {"appIconPath", luau_appIconPath},
        {"togglePanel", luau_togglePanel},
        {"openPath", luau_openPath},
        {"revealPath", luau_revealPath},
        {"copyToClipboard", luau_copyToClipboard},
        {"clipboardText", luau_clipboardText},
    };
  } // namespace

  void bindShellApi(lua_State* L, ApiModuleContext& context) { bind(L, kFunctions, context); }

} // namespace scripting
