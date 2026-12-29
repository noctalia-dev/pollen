#include "shell/bar/widget_gesture_defaults.h"

#include "cli/schema_msg.h"
#include "config/widget_config.h"
#include "core/log.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/plugin_id.h"
#include "pollen-desktop-ipc/recording.h"
#include "scripting/plugin_registry.h"
#include "shell/bar/widgets/volume_widget_definition.h"

#include <array>
#include <nlohmann/json.hpp>
#include <vector>

namespace pollen::desktop::bar {

  namespace {

    constexpr std::array<GestureBinding, 1> kBuiltinDefaults{
        // Middle click opens the widget's own settings; `settings-open-widget` resolves the target
        // from the invoking widget.
        GestureBinding{Gesture::Middle, cli::msg::settingsOpenWidget.name},
    };

    constexpr std::array<GestureBinding, 1> kEmptySpaceDefaults{
        GestureBinding{Gesture::Right, "panel-toggle control-center home"},
    };

    struct TypeDefaults {
      std::string_view type;
      std::span<const GestureBinding> bindings;
    };

    // Widgets whose whole-widget gestures are declared here rather than wired by hand in create().
    constexpr std::array<GestureBinding, 1> kBattery{{{Gesture::Left, "panel-toggle control-center power"}}};
    constexpr std::array<GestureBinding, 2> kBluetooth{
        {{Gesture::Left, "panel-toggle control-center bluetooth"}, {Gesture::Right, "bluetooth-toggle"}}
    };
    constexpr std::array<GestureBinding, 3> kBrightness{
        {{Gesture::Left, "panel-toggle control-center monitor"},
         {Gesture::ScrollUp, "brightness-up"},
         {Gesture::ScrollDown, "brightness-down"}}
    };
    constexpr std::array<GestureBinding, 1> kClipboard{{{Gesture::Left, "panel-toggle clipboard"}}};
    constexpr std::array<GestureBinding, 1> kClock{{{Gesture::Left, "panel-toggle control-center calendar"}}};
    constexpr std::array<GestureBinding, 1> kColorPicker{{{Gesture::Left, "color-pick"}}};
    constexpr std::array<GestureBinding, 1> kControlCenter{{{Gesture::Left, "panel-toggle control-center home"}}};
    constexpr std::array<GestureBinding, 1> kLauncher{{{Gesture::Left, "panel-toggle launcher"}}};
    constexpr std::array<GestureBinding, 2> kNetwork{
        {{Gesture::Left, "panel-toggle control-center network"}, {Gesture::Right, "network-toggle"}}
    };
    constexpr std::array<GestureBinding, 1> kCaffeine{{{Gesture::Left, "caffeine-toggle"}}};
    constexpr std::array<GestureBinding, 1> kKeyboardLayout{{{Gesture::Left, "keyboard-layout-next"}}};
    // Thumb buttons skip tracks; scroll up matches forward.
    constexpr std::array<GestureBinding, 6> kMedia{
        {{Gesture::Left, "panel-toggle control-center media"},
         {Gesture::Right, "media-toggle"},
         {Gesture::Back, "media-previous"},
         {Gesture::Forward, "media-next"},
         {Gesture::ScrollUp, "media-next"},
         {Gesture::ScrollDown, "media-previous"}}
    };
    // Left is a plain on/off toggle, right flips the always-on override.
    constexpr std::array<GestureBinding, 2> kNightlight{
        {{Gesture::Left, "nightlight-toggle"}, {Gesture::Right, "nightlight-force-toggle"}}
    };
    constexpr std::array<GestureBinding, 2> kNotification{
        {{Gesture::Left, "panel-toggle control-center notifications"}, {Gesture::Right, "notification-dnd-toggle"}}
    };
    // Left steps toward performance, right back toward power-saver; scroll up matches left.
    constexpr std::array<GestureBinding, 4> kPowerProfile{
        {{Gesture::Left, "power-cycle next"},
         {Gesture::Right, "power-cycle previous"},
         {Gesture::ScrollUp, "power-cycle next"},
         {Gesture::ScrollDown, "power-cycle previous"}}
    };
    constexpr std::array<GestureBinding, 2> kRecorder{
        {{Gesture::Left, cli::msg::recordingToggle.name}, {Gesture::Right, cli::msg::recordingPauseToggle.name}}
    };
    constexpr std::array<GestureBinding, 1> kScreenshot{{{Gesture::Left, "screenshot-region"}}};
    constexpr std::array<GestureBinding, 1> kSession{{{Gesture::Left, "panel-toggle session"}}};
    constexpr std::array<GestureBinding, 2> kDock{
        {{Gesture::ScrollUp, "dock-cycle previous"}, {Gesture::ScrollDown, "dock-cycle next"}}
    };
    constexpr std::array<GestureBinding, 2> kWorkspaces{
        {{Gesture::ScrollUp, "workspace-cycle previous"}, {Gesture::ScrollDown, "workspace-cycle next"}}
    };
    constexpr std::array<GestureBinding, 3> kWorkspaceLayout{
        {{Gesture::Left, "panel-toggle workspace-layout"},
         {Gesture::ScrollUp, "workspace-layout-cycle previous"},
         {Gesture::ScrollDown, "workspace-layout-cycle next"}}
    };
    constexpr std::array<GestureBinding, 1> kSettings{{{Gesture::Left, "settings-open"}}};
    constexpr std::array<GestureBinding, 1> kSysmon{{{Gesture::Left, "panel-toggle control-center system"}}};
    constexpr std::array<GestureBinding, 1> kWallpaper{{{Gesture::Left, "panel-toggle wallpaper"}}};
    constexpr std::array<GestureBinding, 1> kThemeMode{{{Gesture::Left, "theme-mode-toggle"}}};
    constexpr std::array<GestureBinding, 4> kVolumeOutput{
        {{Gesture::Left, "panel-toggle control-center audio"},
         {Gesture::Right, "volume-mute-toggle"},
         {Gesture::ScrollUp, "volume-up"},
         {Gesture::ScrollDown, "volume-down"}}
    };
    // A volume widget set to the microphone drives the source, not the sink.
    constexpr std::array<GestureBinding, 4> kVolumeInput{
        {{Gesture::Left, "panel-toggle control-center audio"},
         {Gesture::Right, "mic-mute-toggle"},
         {Gesture::ScrollUp, "mic-volume-up"},
         {Gesture::ScrollDown, "mic-volume-down"}}
    };
    constexpr std::array<GestureBinding, 1> kWeather{{{Gesture::Left, "panel-toggle control-center weather"}}};

    constexpr auto kTypeDefaults = std::to_array<TypeDefaults>({
        {"battery", kBattery},
        {"bluetooth", kBluetooth},
        {"brightness", kBrightness},
        {"caffeine", kCaffeine},
        {"clipboard", kClipboard},
        {"clock", kClock},
        {"color_picker", kColorPicker},
        {"control-center", kControlCenter},
        {"keyboard_layout", kKeyboardLayout},
        {"launcher", kLauncher},
        {"media", kMedia},
        {"network", kNetwork},
        {"nightlight", kNightlight},
        {"notifications", kNotification},
        {"power_profile", kPowerProfile},
        {ipc::recording::widgetType, kRecorder},
        {"screenshot", kScreenshot},
        {"session", kSession},
        {"settings", kSettings},
        {"sysmon", kSysmon},
        {"dock", kDock},
        {"theme_mode", kThemeMode},
        {"wallpaper", kWallpaper},
        {"weather", kWeather},
        {"workspace_layout", kWorkspaceLayout},
        {"workspaces", kWorkspaces},
    });

    struct TypeReserved {
      std::string_view type;
      GestureMask gestures;
    };

    const std::array<TypeReserved, 5> kTypeReserved{{
        // The replay widget has separate save and stop buttons.
        {ipc::recording::replayWidgetType, GestureMask{Gesture::Left}},
        // Left activates an individual workspace.
        {"workspaces", GestureMask{Gesture::Left}},
        // Left activates a task, right opens its menu. Icons also take middle, but labels and gaps leave it free.
        {"dock", GestureMask{Gesture::Left, Gesture::Right}},
        // Left activates a tray item, right opens its menu.
        {"tray", GestureMask{Gesture::Left, Gesture::Right}},
        // Right opens the capture menu, a popup anchored to this widget.
        {"screenshot", GestureMask{Gesture::Right}},
    }};

    constexpr Logger kLog("bar.actions");

    // A plugin [[widget]] entry declares its defaults in plugin.toml, where the settings GUI can
    // read them too. The manifest parser keeps them as strings, so the vocabulary is checked here.
    const scripting::PluginEntry* pluginWidget(std::string_view type) {
      if (!ipc::isValidPluginEntryId(type)) {
        return nullptr;
      }
      auto& registry = scripting::PluginRegistry::instance();
      registry.ensureScanned();
      const auto resolved = registry.resolve(type);
      return resolved && resolved->entry->kind == scripting::PluginEntryKind::Widget ? resolved->entry : nullptr;
    }

    std::vector<GestureBinding> pluginGestureDefaults(std::string_view type) {
      const auto* entry = pluginWidget(type);
      if (!entry || !entry->widgetCapabilities.actions) {
        return {};
      }
      std::vector<GestureBinding> bindings;
      bindings.reserve(entry->widgetActions.size());
      for (const auto& [gestureKey, action] : entry->widgetActions) {
        const auto gesture = parseGestureKey(gestureKey);
        if (!gesture.has_value()) {
          kLog.error("{}: [widget.actions] '{}' is not a gesture", type, gestureKey);
          continue;
        }
        bindings.push_back(GestureBinding{*gesture, action});
      }
      return bindings;
    }

  } // namespace

  std::span<const GestureBinding> builtinGestureDefaults() noexcept { return kBuiltinDefaults; }

  std::span<const GestureBinding> emptySpaceGestureDefaults() noexcept { return kEmptySpaceDefaults; }

  std::vector<GestureBinding> gestureDefaultsForType(std::string_view type, const WidgetConfig* config) {
    const auto collect = [](std::span<const GestureBinding> bindings) {
      return std::vector<GestureBinding>(bindings.begin(), bindings.end());
    };

    if (type == "volume") {
      const auto device = volumeWidgetDefinition().resolve(config, type).device;
      return collect(
          device == VolumeWidgetTarget::Input ? std::span<const GestureBinding>(kVolumeInput)
                                              : std::span<const GestureBinding>(kVolumeOutput)
      );
    }
    for (const auto& entry : kTypeDefaults) {
      if (entry.type == type) {
        return collect(entry.bindings);
      }
    }
    return pluginGestureDefaults(type);
  }

  GestureMask reservedGesturesForType(std::string_view type) {
    for (const auto& entry : kTypeReserved) {
      if (entry.type == type) {
        return entry.gestures;
      }
    }
    GestureMask mask;
    const auto* plugin = pluginWidget(type);
    if (type == "spacer" || (plugin && !plugin->widgetCapabilities.actions)) {
      for (auto gesture : allGestures()) {
        mask.set(gesture);
      }
    }
    return mask;
  }

  std::unordered_map<std::string, std::string>
  defaultActionsForType(std::string_view type, const WidgetConfig* config) {
    std::unordered_map<std::string, std::string> actions;
    const auto reserved = reservedGesturesForType(type);
    const bool plugin = ipc::isValidPluginEntryId(type);
    const auto apply = [&](std::span<const GestureBinding> bindings) {
      for (const auto& binding : bindings) {
        if (!reserved.contains(binding.gesture) && (!plugin || parseWidgetAction(binding.action))) {
          actions[std::string(gestureConfigKey(binding.gesture))] = binding.action;
        }
      }
    };
    apply(builtinGestureDefaults());
    const auto typeDefaults = gestureDefaultsForType(type, config);
    apply(typeDefaults);
    return actions;
  }

  nlohmann::json instanceActionsJson(const Config& config) {
    namespace keys = ipc::widget_actions;
    auto instances = nlohmann::json::object();
    auto monitors = nlohmann::json::object();
    // Only microphone and speaker controls have different defaults within one type.
    for (const auto& [name, widget] : config.widgets) {
      if ((widget.type.empty() ? name : widget.type) == "volume") {
        instances[name] = defaultActionsForType("volume", &widget);
      }
    }
    for (const auto& bar : config.bars) {
      for (const auto& monitor : bar.monitorOverrides) {
        for (const auto& [name, widget] : monitor.widgets) {
          if (widget.hasSetting("device")) {
            const auto resolved = pollen::desktop::config::resolveBarWidget(config, name, &widget);
            if (resolved.type == "volume") {
              monitors[bar.name][monitor.match][name] = defaultActionsForType(resolved.type, &resolved);
            }
          }
        }
      }
    }
    return {{keys::instances, std::move(instances)}, {keys::monitors, std::move(monitors)}};
  }

} // namespace pollen::desktop::bar
