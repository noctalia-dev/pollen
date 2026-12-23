#include "scripting/api/notification_api.h"

#include "notification/notifications.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <cmath>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace scripting {

  namespace {
    // platform.notify options; the same limits as panel.openContextMenu items.
    constexpr std::size_t kNotifyMaxActionIdBytes = 128;
    constexpr std::size_t kNotifyMaxActionLabelBytes = 512;
    constexpr std::size_t kNotifyMaxCallbackBytes = 128;

    // Reads a string field of the table at `tableIndex` that must hold 1..maxBytes bytes.
    std::string requiredNotifyStringField(
        lua_State* L, int tableIndex, const char* field, std::size_t maxBytes, const char* api, const std::string& what
    ) {
      lua_getfield(L, tableIndex, field);
      std::size_t len = 0;
      const char* value = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &len) : nullptr;
      if (value == nullptr || len == 0 || len > maxBytes) {
        luaL_error(L, "%s: %s must contain 1..%zu bytes", api, what.c_str(), maxBytes);
      }
      std::string out(value, len);
      lua_pop(L, 1);
      return out;
    }

    // Reads the optional options table of platform.notify/notifyError at `index`.
    ScriptNotifyActions readNotifyOptions(lua_State* L, int index, const char* api) {
      ScriptNotifyActions out;
      if (lua_isnoneornil(L, index)) {
        return out;
      }
      luaL_checktype(L, index, LUA_TTABLE);

      lua_getfield(L, index, "actions");
      const int actionTable = lua_gettop(L);
      const int actionCount = lua_istable(L, actionTable) ? lua_objlen(L, actionTable) : 0;
      if (actionCount < 1 || actionCount > static_cast<int>(kMaxNotificationActions)) {
        luaL_error(
            L, "%s: options.actions must be an array of 1..%d actions", api, static_cast<int>(kMaxNotificationActions)
        );
      }
      out.actions.reserve(static_cast<std::size_t>(actionCount) * 2);
      for (int i = 1; i <= actionCount; ++i) {
        lua_rawgeti(L, actionTable, i);
        if (!lua_istable(L, -1)) {
          luaL_error(L, "%s: actions[%d] must be a table", api, i);
        }
        const int actionIndex = lua_gettop(L);
        std::string id = requiredNotifyStringField(
            L, actionIndex, "id", kNotifyMaxActionIdBytes, api, std::format("actions[{}].id", i)
        );
        if (id == "inline-reply") {
          luaL_error(L, "%s: actions[%d].id \"inline-reply\" is reserved", api, i);
        }
        for (std::size_t existing = 0; existing < out.actions.size(); existing += 2) {
          if (out.actions[existing] == id) {
            luaL_error(L, "%s: duplicate action id \"%s\"", api, id.c_str());
          }
        }
        std::string label = requiredNotifyStringField(
            L, actionIndex, "label", kNotifyMaxActionLabelBytes, api, std::format("actions[{}].label", i)
        );
        out.actions.push_back(std::move(id));
        out.actions.push_back(std::move(label));
        lua_pop(L, 1);
      }
      lua_pop(L, 1);

      out.onAction = requiredNotifyStringField(L, index, "onAction", kNotifyMaxCallbackBytes, api, "options.onAction");

      lua_getfield(L, index, "context");
      switch (lua_type(L, -1)) {
      case LUA_TNIL:
        break;
      case LUA_TBOOLEAN:
        out.context = lua_toboolean(L, -1) != 0;
        break;
      case LUA_TNUMBER:
        out.context = lua_tonumber(L, -1);
        break;
      case LUA_TSTRING: {
        std::size_t len = 0;
        const char* value = lua_tolstring(L, -1, &len);
        out.context = std::string(value, len);
        break;
      }
      default:
        luaL_error(L, "%s: options.context must be a string, number, boolean, or nil", api);
      }
      lua_pop(L, 1);
      return out;
    }

    int queueNotification(lua_State* L, ScriptSideEffectKind kind, const char* api) {
      const char* title = luaL_checkstring(L, 1);
      const char* body = luaL_optstring(L, 2, "");
      ScriptNotifyActions actions = readNotifyOptions(L, 3, api);
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = kind,
           .title = title,
           .body = body,
           .extra = std::move(actions.onAction),
           .notificationActions = std::move(actions.actions),
           .notificationContext = std::move(actions.context)}
      );
      return 0;
    }

    int luau_notify(lua_State* L) { return queueNotification(L, ScriptSideEffectKind::NotifyInfo, "platform.notify"); }

    int luau_notifyError(lua_State* L) {
      return queueNotification(L, ScriptSideEffectKind::NotifyError, "platform.notifyError");
    }

    // platform.osd.show(icon: string, value: string?, opts: { progress: number?, inactive: boolean? }?)
    int luau_osd_show(lua_State* L) {
      const std::string_view icon = checkString(L, 1);
      if (icon.empty()) {
        luaL_argerror(L, 1, "expected a non-empty glyph name");
      }
      size_t valueLen = 0;
      const char* value = luaL_optlstring(L, 2, "", &valueLen);

      std::optional<double> progress;
      bool inactive = false;
      if (!lua_isnoneornil(L, 3)) {
        luaL_checktype(L, 3, LUA_TTABLE);

        lua_getfield(L, 3, "progress");
        if (!lua_isnil(L, -1)) {
          if (lua_type(L, -1) != LUA_TNUMBER) {
            luaL_error(L, "osd.show: progress must be a number");
          }
          progress = lua_tonumber(L, -1);
          // std::clamp passes NaN through, so reject it here where the plugin author sees the error.
          if (std::isnan(*progress)) {
            luaL_error(L, "osd.show: progress must not be NaN");
          }
        }
        lua_pop(L, 1);

        lua_getfield(L, 3, "inactive");
        if (!lua_isnil(L, -1)) {
          if (lua_type(L, -1) != LUA_TBOOLEAN) {
            luaL_error(L, "osd.show: inactive must be a boolean");
          }
          inactive = lua_toboolean(L, -1) != 0;
        }
        lua_pop(L, 1);
      }

      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::ShowOsd,
           .title = std::string(icon),
           .body = std::string(value, valueLen),
           .flag = inactive,
           .number = progress}
      );
      return 0;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"notify", luau_notify},
        {"notifyError", luau_notifyError},
    };
    constexpr luaL_Reg kOsdFunctions[] = {{"show", luau_osd_show}};
  } // namespace

  void bindNotificationApi(lua_State* L, ApiModuleContext& context) {
    bind(L, kFunctions, context);
    bindTable(L, "osd", kOsdFunctions, context);
  }

} // namespace scripting
