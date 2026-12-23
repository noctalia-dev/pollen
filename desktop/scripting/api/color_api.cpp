#include "scripting/api/color_api.h"

#include "core/deferred_call.h"
#include "render/core/color.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "shell/dialogs/color_picker_dialog.h"
#include "ui/palette.h"

#include <stdexcept>

namespace scripting {

  namespace {
    int luau_isDarkMode(lua_State* L) {
      lua_pushboolean(L, boundOwner<ApiModuleContext>(L).shell.isDarkMode() ? 1 : 0);
      return 1;
    }

    // getColor(role) -> "#RRGGBB" or nil.
    // Resolves a color role (e.g. "primary", "surface", "on_surface") against the
    // active theme palette. Returns nil for unknown role names.
    int luau_getColor(lua_State* L) {
      const std::string_view role = checkString(L, 1);
      const auto colorRole = colorRoleFromToken(role);
      if (!colorRole.has_value()) {
        lua_pushnil(L);
        return 1;
      }
      const std::string hex = formatRgbHex(colorForRoleSnapshot(*colorRole));
      pushString(L, hex);
      return 1;
    }

    int luau_openColorPicker(lua_State* L) {
      const std::string_view colorText = checkString(L, 1);
      luaL_checktype(L, 2, LUA_TFUNCTION);

      if (colorText.size() != 7 || colorText.front() != '#') {
        luaL_argerror(L, 1, "expected a color in #RRGGBB format");
        return 0;
      }

      Color initialColor;
      try {
        initialColor = hex(colorText);
      } catch (const std::invalid_argument&) {
        luaL_argerror(L, 1, "expected a color in #RRGGBB format");
        return 0;
      }

      auto& api = boundOwner<ColorApi>(L);

      const int callbackRef = lua_ref(L, 2);
      const bool ok = api.openPicker(initialColor, callbackRef);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"isDarkMode", luau_isDarkMode},
        {"getColor", luau_getColor},
    };
    constexpr luaL_Reg kPickerFunctions[] = {{"openColorPicker", luau_openColorPicker}};
  } // namespace

  void ColorApi::bindTo(lua_State* L) {
    bind(L, kFunctions, m_context);
    bind(L, kPickerFunctions, *this);
  }

  bool ColorApi::openPicker(const Color& initialColor, int callbackRef) {
    if (m_pickerCallback.has_value() || !m_pickerResultHandler) {
      return false;
    }

    m_pickerCallback = callbackRef;
    DeferredCall::callLater([hostId = m_context.hostId, callbackRef, initialColor,
                             handler = m_pickerResultHandler] mutable {
      ColorPickerDialogOptions options;
      options.initialColor = initialColor;
      (void)ColorPickerDialog::open(
          std::move(options), [hostId, callbackRef, handler = std::move(handler)](std::optional<Color> result) mutable {
            std::optional<std::string> color;
            if (result.has_value()) {
              color = formatRgbHex(*result);
            }
            handler(hostId, callbackRef, std::move(color));
          }
      );
    });
    return true;
  }

  bool ColorApi::callPickerCallback(
      int callbackRef, const std::optional<std::string>& color, std::chrono::milliseconds budget
  ) {
    lua_State* L = m_context.thread;
    m_pickerCallback.reset();
    lua_getref(L, callbackRef);
    lua_unref(L, callbackRef);
    if (color.has_value()) {
      pushString(L, *color);
    } else {
      lua_pushnil(L);
    }
    return m_context.calls.call(L, "color picker callback", 1, budget);
  }

} // namespace scripting
