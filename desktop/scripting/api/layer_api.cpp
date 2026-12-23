#include "scripting/api/layer_api.h"

#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/plugin_layer_config.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace scripting {

  namespace {
    constexpr std::int64_t kMaxLayerExtent = 1 << 16;

    std::string checkLayerEntryId(lua_State* L, const char* fn) {
      const std::string_view id = checkString(L, 1);
      if (id.empty() || id.contains(':') || id.contains('/')) {
        luaL_error(L, "platform.layer.%s: expected the entry id of one of this plugin's [[layer]] entries", fn);
      }
      return std::string(id);
    }

    std::int32_t checkLayerInteger(lua_State* L, int index, std::int64_t min, const char* what) {
      if (lua_type(L, index) != LUA_TNUMBER) {
        luaL_error(L, "platform.layer.configure: %s must be an integer", what);
      }
      const double value = lua_tonumber(L, index);
      if (!std::isfinite(value)
          || std::trunc(value) != value
          || value < static_cast<double>(min)
          || value > static_cast<double>(kMaxLayerExtent)) {
        luaL_error(
            L, "platform.layer.configure: %s must be an integer between %d and %d", what, static_cast<int>(min),
            static_cast<int>(kMaxLayerExtent)
        );
      }
      return static_cast<std::int32_t>(value);
    }

    std::string_view checkLayerString(lua_State* L, int index, const char* what) {
      if (lua_type(L, index) != LUA_TSTRING) {
        luaL_error(L, "platform.layer.configure: %s must be a string", what);
      }
      size_t len = 0;
      const char* value = lua_tolstring(L, index, &len);
      return {value, len};
    }

    PluginLayerConfigPatch readLayerPatch(lua_State* L, int table) {
      PluginLayerConfigPatch patch;
      lua_pushnil(L);
      while (lua_next(L, table) != 0) {
        const int value = lua_gettop(L);
        if (lua_type(L, -2) != LUA_TSTRING) {
          luaL_error(L, "platform.layer.configure: property names must be strings");
        }
        const std::string_view key = lua_tostring(L, -2);
        if (key == "layer") {
          const auto level = parsePluginLayerLevel(checkLayerString(L, value, "layer"));
          if (!level.has_value()) {
            luaL_error(L, R"(platform.layer.configure: layer must be "background", "bottom", "top", or "overlay")");
          }
          patch.layer = level;
        } else if (key == "anchors") {
          luaL_checktype(L, value, LUA_TTABLE);
          std::uint32_t anchors = 0;
          const int count = lua_objlen(L, value);
          for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, value, i);
            const auto anchor =
                lua_type(L, -1) == LUA_TSTRING ? parsePluginLayerAnchor(lua_tostring(L, -1)) : std::nullopt;
            if (!anchor.has_value() || (anchors & *anchor) != 0) {
              luaL_error(
                  L,
                  R"(platform.layer.configure: anchors must list distinct values from "top", "bottom", "left", "right")"
              );
            }
            anchors |= *anchor;
            lua_pop(L, 1);
          }
          patch.anchors = anchors;
        } else if (key == "width") {
          patch.width = static_cast<std::uint32_t>(checkLayerInteger(L, value, 0, "width"));
        } else if (key == "height") {
          patch.height = static_cast<std::uint32_t>(checkLayerInteger(L, value, 0, "height"));
        } else if (key == "margins") {
          luaL_checktype(L, value, LUA_TTABLE);
          PluginLayerMargins margins;
          const std::pair<const char*, std::int32_t*> sides[] = {
              {"top", &margins.top}, {"right", &margins.right}, {"bottom", &margins.bottom}, {"left", &margins.left}
          };
          for (const auto& [side, target] : sides) {
            lua_getfield(L, value, side);
            if (!lua_isnil(L, -1)) {
              *target = checkLayerInteger(L, lua_gettop(L), -kMaxLayerExtent, "margins");
            }
            lua_pop(L, 1);
          }
          patch.margins = margins;
        } else if (key == "exclusiveZone") {
          if (lua_type(L, value) == LUA_TSTRING && std::string_view(lua_tostring(L, value)) == "auto") {
            patch.exclusiveZone = std::optional<std::int32_t>{};
          } else {
            patch.exclusiveZone = std::optional<std::int32_t>{checkLayerInteger(L, value, -1, "exclusiveZone")};
          }
        } else if (key == "keyboard") {
          const auto keyboard = parsePluginLayerKeyboard(checkLayerString(L, value, "keyboard"));
          if (!keyboard.has_value()) {
            luaL_error(L, R"(platform.layer.configure: keyboard must be "none", "on_demand", or "exclusive")");
          }
          patch.keyboard = keyboard;
        } else if (key == "clickThrough") {
          luaL_checktype(L, value, LUA_TBOOLEAN);
          patch.clickThrough = lua_toboolean(L, value) != 0;
        } else if (key == "output") {
          const std::string_view output = checkLayerString(L, value, "output");
          if (output.empty()) {
            luaL_error(L, "platform.layer.configure: output must not be empty");
          }
          patch.output = std::string(output);
        } else {
          luaL_error(L, "platform.layer.configure: unknown property '%s'", std::string(key).c_str());
        }
        lua_pop(L, 1);
      }
      return patch;
    }

    void queueLayerCommand(
        lua_State* L, PluginLayerCommand command, const std::string& localEntryId, PluginLayerConfigPatch patch
    ) {
      auto& context = boundOwner<ApiModuleContext>(L);
      context.queue({
          .kind = ScriptSideEffectKind::LayerCommand,
          .title = context.pluginId + ":" + localEntryId,
          .layerCommand = command,
          .layerPatch = std::move(patch),
      });
    }

    int luau_layer_show(lua_State* L) {
      std::string id = checkLayerEntryId(L, "show");
      queueLayerCommand(L, PluginLayerCommand::Show, id, {});
      return 0;
    }

    int luau_layer_hide(lua_State* L) {
      std::string id = checkLayerEntryId(L, "hide");
      queueLayerCommand(L, PluginLayerCommand::Hide, id, {});
      return 0;
    }

    int luau_layer_configure(lua_State* L) {
      std::string id = checkLayerEntryId(L, "configure");
      luaL_checktype(L, 2, LUA_TTABLE);
      auto patch = readLayerPatch(L, 2);
      queueLayerCommand(L, PluginLayerCommand::Configure, id, std::move(patch));
      return 0;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"show", luau_layer_show},
        {"hide", luau_layer_hide},
        {"configure", luau_layer_configure},
    };
  } // namespace

  void bindLayerApi(lua_State* L, ApiModuleContext& context) { bindTable(L, "layer", kFunctions, context); }

} // namespace scripting
