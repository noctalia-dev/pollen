#include "config/config_compare.h"

#include "config/schema/ranges.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace noctalia::config {

  namespace {

    template <typename T, typename Equal>
    bool vectorEqual(const std::vector<T>& a, const std::vector<T>& b, Equal equal) {
      if (a.size() != b.size()) {
        return false;
      }
      for (std::size_t i = 0; i < a.size(); ++i) {
        if (!equal(a[i], b[i])) {
          return false;
        }
      }
      return true;
    }

    std::optional<double> numericWidgetSetting(const WidgetSettingValue& value) {
      if (const auto* i = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*i);
      }
      if (const auto* d = std::get_if<double>(&value)) {
        return *d;
      }
      return std::nullopt;
    }

    bool widgetSettingEqual(const WidgetSettingValue& a, const WidgetSettingValue& b) {
      const auto aNum = numericWidgetSetting(a);
      const auto bNum = numericWidgetSetting(b);
      if (aNum.has_value() || bNum.has_value()) {
        return aNum.has_value() && bNum.has_value() && *aNum == *bNum;
      }
      if (a.index() != b.index()) {
        return false;
      }
      return std::visit(
          [&](const auto& av) {
            using T = std::decay_t<decltype(av)>;
            const auto* bv = std::get_if<T>(&b);
            return bv != nullptr && av == *bv;
          },
          a
      );
    }

    bool widgetSettingsEqual(
        const std::unordered_map<std::string, WidgetSettingValue>& a,
        const std::unordered_map<std::string, WidgetSettingValue>& b
    ) {
      if (a.size() != b.size()) {
        return false;
      }
      return std::ranges::all_of(a, [&](const auto& entry) {
        const auto& [key, value] = entry;
        const auto it = b.find(key);
        return it != b.end() && widgetSettingEqual(value, it->second);
      });
    }

    // PluginsConfig equality that compares the open-ended pluginSettings map with int/double coercion
    // (widgetSettingsEqual) instead of the defaulted operator==, same reason as widgets.
    bool pluginsConfigEqual(const PluginsConfig& a, const PluginsConfig& b) {
      if (a.sources != b.sources
          || a.enabled != b.enabled
          || a.autoUpdate != b.autoUpdate
          || a.pluginSettings.size() != b.pluginSettings.size()) {
        return false;
      }
      return std::ranges::all_of(a.pluginSettings, [&](const auto& entry) {
        const auto& [id, aMap] = entry;
        const auto it = b.pluginSettings.find(id);
        return it != b.pluginSettings.end() && widgetSettingsEqual(aMap, it->second);
      });
    }

    // Like DesktopWidgetState's defaulted operator==, but compares the settings map with int/double coercion
    // (widgetSettingsEqual) instead of exact variant equality.
    bool desktopWidgetEqual(const DesktopWidgetState& a, const DesktopWidgetState& b) {
      return a.id == b.id
          && a.type == b.type
          && a.outputName == b.outputName
          && a.cx == b.cx
          && a.cy == b.cy
          && a.placementWidth == b.placementWidth
          && a.placementHeight == b.placementHeight
          && a.boxWidth == b.boxWidth
          && a.boxHeight == b.boxHeight
          && a.rotationRad == b.rotationRad
          && a.flipX == b.flipX
          && a.flipY == b.flipY
          && a.enabled == b.enabled
          && widgetSettingsEqual(a.settings, b.settings);
    }

    bool desktopWidgetsConfigEqual(const DesktopWidgetsConfig& a, const DesktopWidgetsConfig& b) {
      return a.enabled == b.enabled
          && a.schemaVersion == b.schemaVersion
          && a.grid == b.grid
          && vectorEqual(a.widgets, b.widgets, desktopWidgetEqual);
    }

    bool lockscreenWidgetsConfigEqual(const LockscreenWidgetsConfig& a, const LockscreenWidgetsConfig& b) {
      return a.enabled == b.enabled
          && a.schemaVersion == b.schemaVersion
          && a.grid == b.grid
          && vectorEqual(a.widgets, b.widgets, desktopWidgetEqual);
    }

    // Compares two bars ignoring their monitor-override lists (those are resolved + compared separately by
    // barConfigEqual). BarConfig's defaulted operator== covers every field, so new bar fields participate
    // automatically; no list to keep in sync here.
    bool barBaseConfigEqual(const BarConfig& a, const BarConfig& b) {
      BarConfig aa = a;
      BarConfig bb = b;
      aa.monitorOverrides.clear();
      bb.monitorOverrides.clear();
      return aa == bb;
    }

    BarConfig applyMonitorOverrideForComparison(const BarConfig& base, const BarMonitorOverride& ovr) {
      BarConfig resolved = base;
      resolved.monitorOverrides.clear();
      if (ovr.position) {
        resolved.position = *ovr.position;
      }
      if (ovr.enabled) {
        resolved.enabled = *ovr.enabled;
      }
      if (ovr.autoHide) {
        resolved.autoHide = *ovr.autoHide;
      }
      if (ovr.autoHideDelayMs) {
        resolved.autoHideDelayMs = *ovr.autoHideDelayMs;
      }
      if (ovr.smartAutoHide) {
        resolved.smartAutoHide = *ovr.smartAutoHide;
      }
      if (ovr.autoHideReserveSpace) {
        resolved.autoHideReserveSpace = *ovr.autoHideReserveSpace;
      }
      if (ovr.showOnWorkspaceSwitch) {
        resolved.showOnWorkspaceSwitch = *ovr.showOnWorkspaceSwitch;
      }
      if (ovr.reserveSpace) {
        resolved.reserveSpace = *ovr.reserveSpace;
      }
      if (ovr.thickness) {
        resolved.thickness = *ovr.thickness;
      }
      if (ovr.backgroundOpacity) {
        resolved.backgroundOpacity = *ovr.backgroundOpacity;
      }
      if (ovr.compositorBlur) {
        resolved.compositorBlur = *ovr.compositorBlur;
      }
      if (ovr.border) {
        resolved.border = *ovr.border;
      }
      if (ovr.borderWidth) {
        resolved.borderWidth = *ovr.borderWidth;
      }
      if (ovr.radius) {
        resolved.radius = *ovr.radius;
        resolved.radiusTopLeft = *ovr.radius;
        resolved.radiusTopRight = *ovr.radius;
        resolved.radiusBottomLeft = *ovr.radius;
        resolved.radiusBottomRight = *ovr.radius;
      }
      if (ovr.radiusTopLeft) {
        resolved.radiusTopLeft = *ovr.radiusTopLeft;
      }
      if (ovr.radiusTopRight) {
        resolved.radiusTopRight = *ovr.radiusTopRight;
      }
      if (ovr.radiusBottomLeft) {
        resolved.radiusBottomLeft = *ovr.radiusBottomLeft;
      }
      if (ovr.radiusBottomRight) {
        resolved.radiusBottomRight = *ovr.radiusBottomRight;
      }
      if (ovr.concaveEdgeCorners) {
        resolved.concaveEdgeCorners = *ovr.concaveEdgeCorners;
      }
      if (ovr.marginEnds) {
        resolved.marginEnds = *ovr.marginEnds;
      }
      if (ovr.marginEdge) {
        resolved.marginEdge = *ovr.marginEdge;
      }
      if (ovr.marginOppositeEdge) {
        resolved.marginOppositeEdge = *ovr.marginOppositeEdge;
      }
      if (ovr.padding) {
        resolved.padding = *ovr.padding;
      }
      if (ovr.widgetSpacing) {
        resolved.widgetSpacing = *ovr.widgetSpacing;
      }
      if (ovr.shadow) {
        resolved.shadow = *ovr.shadow;
      }
      if (ovr.contactShadow) {
        resolved.contactShadow = *ovr.contactShadow;
      }
      if (ovr.panelOverlap) {
        resolved.panelOverlap = *ovr.panelOverlap;
      }
      if (ovr.capsuleThickness) {
        resolved.capsuleThickness = *ovr.capsuleThickness;
      }
      if (ovr.fontFamily) {
        resolved.fontFamily = *ovr.fontFamily;
      }
      if (ovr.startWidgets) {
        resolved.startWidgets = *ovr.startWidgets;
      }
      if (ovr.centerWidgets) {
        resolved.centerWidgets = *ovr.centerWidgets;
      }
      if (ovr.endWidgets) {
        resolved.endWidgets = *ovr.endWidgets;
      }
      if (ovr.scale) {
        resolved.scale = *ovr.scale;
      }
      if (ovr.fontScale) {
        resolved.fontScale = *ovr.fontScale;
      }
      if (ovr.widgetCapsuleDefault) {
        resolved.widgetCapsuleDefault = *ovr.widgetCapsuleDefault;
      }
      if (ovr.widgetCapsuleFill) {
        resolved.widgetCapsuleFill = *ovr.widgetCapsuleFill;
      }
      if (ovr.widgetCapsuleBorderSpecified) {
        resolved.widgetCapsuleBorderSpecified = true;
        resolved.widgetCapsuleBorder = ovr.widgetCapsuleBorder;
      }
      if (ovr.widgetCapsuleForeground) {
        resolved.widgetCapsuleForeground = *ovr.widgetCapsuleForeground;
      }
      if (ovr.widgetColor) {
        resolved.widgetColor = *ovr.widgetColor;
      }
      if (ovr.widgetIconColor) {
        resolved.widgetIconColor = *ovr.widgetIconColor;
      }
      if (ovr.widgetCapsuleGroups) {
        resolved.widgetCapsuleGroups = *ovr.widgetCapsuleGroups;
      }
      if (ovr.widgetCapsulePadding) {
        resolved.widgetCapsulePadding = std::clamp(static_cast<float>(*ovr.widgetCapsulePadding), 0.0F, 48.0F);
      }
      if (ovr.widgetCapsuleRadius.has_value()) {
        resolved.widgetCapsuleRadius = std::clamp(*ovr.widgetCapsuleRadius, 0.0, 80.0);
      }
      if (ovr.widgetCapsuleOpacity) {
        resolved.widgetCapsuleOpacity = std::clamp(static_cast<float>(*ovr.widgetCapsuleOpacity), 0.0F, 1.0F);
      }
      if (ovr.widgetCapsuleBorderWidth) {
        resolved.widgetCapsuleBorderWidth = noctalia::config::schema::applyRange(
            *ovr.widgetCapsuleBorderWidth, noctalia::config::schema::kBarCapsuleBorderWidthRange
        );
      }
      if (ovr.hoverHighlight) {
        resolved.hoverHighlight = *ovr.hoverHighlight;
      }
      if (ovr.showTooltip) {
        resolved.showTooltip = *ovr.showTooltip;
      }
      if (ovr.deadZone.actions) {
        resolved.deadZone.actions = *ovr.deadZone.actions;
      }
      if (ovr.deadZone.clickThrough) {
        resolved.deadZone.clickThrough = *ovr.deadZone.clickThrough;
      }
      return resolved;
    }

    bool barMonitorOverrideEqual(const BarConfig& base, const BarMonitorOverride& a, const BarMonitorOverride& b) {
      return a.match == b.match
          && barBaseConfigEqual(applyMonitorOverrideForComparison(base, a), applyMonitorOverrideForComparison(base, b));
    }

    bool barConfigEqual(const BarConfig& a, const BarConfig& b) {
      return barBaseConfigEqual(a, b)
          && vectorEqual(
                 a.monitorOverrides, b.monitorOverrides,
                 [&a](const BarMonitorOverride& lhs, const BarMonitorOverride& rhs) {
                   return barMonitorOverrideEqual(a, lhs, rhs);
                 }
          );
    }

    bool widgetConfigEqual(const WidgetConfig& a, const WidgetConfig& b) {
      return a.type == b.type && widgetSettingsEqual(a.settings, b.settings) && a.tables == b.tables;
    }

    bool widgetMapEqual(
        const std::unordered_map<std::string, WidgetConfig>& a, const std::unordered_map<std::string, WidgetConfig>& b
    ) {
      if (a.size() != b.size()) {
        return false;
      }
      return std::ranges::all_of(a, [&](const auto& entry) {
        const auto& [key, value] = entry;
        const auto it = b.find(key);
        return it != b.end() && widgetConfigEqual(value, it->second);
      });
    }

    bool keybindSetEqual(const std::vector<KeyChord>& a, const std::vector<KeyChord>& b, KeybindAction action) {
      if (a == b) {
        return true;
      }
      if (a.empty()) {
        return b == defaultKeybindSet(action);
      }
      if (b.empty()) {
        return a == defaultKeybindSet(action);
      }
      return false;
    }

    bool keybindsConfigEqual(const KeybindsConfig& a, const KeybindsConfig& b) {
      if (a == b) {
        return true;
      }
      return keybindSetEqual(a.validate, b.validate, KeybindAction::Validate)
          && keybindSetEqual(a.cancel, b.cancel, KeybindAction::Cancel)
          && keybindSetEqual(a.left, b.left, KeybindAction::Left)
          && keybindSetEqual(a.right, b.right, KeybindAction::Right)
          && keybindSetEqual(a.up, b.up, KeybindAction::Up)
          && keybindSetEqual(a.down, b.down, KeybindAction::Down)
          && keybindSetEqual(a.tabNext, b.tabNext, KeybindAction::TabNext)
          && keybindSetEqual(a.tabPrevious, b.tabPrevious, KeybindAction::TabPrevious)
          && keybindSetEqual(a.categoryNext, b.categoryNext, KeybindAction::CategoryNext)
          && keybindSetEqual(a.categoryPrevious, b.categoryPrevious, KeybindAction::CategoryPrevious)
          && keybindSetEqual(a.deleteEntry, b.deleteEntry, KeybindAction::Delete)
          && keybindSetEqual(a.copy, b.copy, KeybindAction::Copy)
          && keybindSetEqual(a.save, b.save, KeybindAction::Save)
          && keybindSetEqual(a.selectAll, b.selectAll, KeybindAction::SelectAll);
    }

    // Override-effectiveness equality. Every config section uses its compiler-generated operator== (exact
    // member-wise compare) so that adding a field cannot silently break override persistence. The only
    // exceptions are the sections whose comparison carries semantics operator== can't express:
    //   - bars: monitor overrides are resolved + clamped before comparing (barConfigEqual)
    //   - widgets / desktop widgets: settings compared with int/double coercion (widgetMapEqual / desktopWidgetEqual)
    //   - keybinds: an empty configured set and its built-in default set have the same runtime behavior
  } // namespace

  bool isWidgetSettingOverridePath(const std::vector<std::string>& path) {
    return path.size() == 3 && path[0] == "widget";
  }

  bool isPluginSettingOverridePath(const std::vector<std::string>& path) {
    // {"plugin_settings", pluginId, key}; pluginId is "author/plugin".
    return path.size() == 3 && path[0] == "plugin_settings";
  }

  bool configEqual(const Config& a, const Config& b) {
    return vectorEqual(a.bars, b.bars, barConfigEqual)
        && widgetMapEqual(a.widgets, b.widgets)
        && desktopWidgetsConfigEqual(a.desktopWidgets, b.desktopWidgets)
        && a.hotCorners == b.hotCorners
        && lockscreenWidgetsConfigEqual(a.lockscreenWidgets, b.lockscreenWidgets)
        && a.wallpaper == b.wallpaper
        && a.backdrop == b.backdrop
        && a.lockscreen == b.lockscreen
        && a.dock == b.dock
        && a.shell == b.shell
        && a.osd == b.osd
        && a.notification == b.notification
        && a.weather == b.weather
        && a.calendar == b.calendar
        && a.system == b.system
        && a.audio == b.audio
        && a.brightness == b.brightness
        && a.battery == b.battery
        && a.bluetooth == b.bluetooth
        && keybindsConfigEqual(a.keybinds, b.keybinds)
        && a.nightlight == b.nightlight
        && a.location == b.location
        && a.idle == b.idle
        && a.hooks == b.hooks
        && a.theme == b.theme
        && a.accessibility == b.accessibility
        && a.controlCenter == b.controlCenter
        && pluginsConfigEqual(a.plugins, b.plugins);
  }

  ConfigChangeSet computeConfigChangeSet(const Config& prev, const Config& next) {
    return ConfigChangeSet{
        .bars = !vectorEqual(prev.bars, next.bars, barConfigEqual),
        .widgets = !widgetMapEqual(prev.widgets, next.widgets),
        .desktopWidgets = !desktopWidgetsConfigEqual(prev.desktopWidgets, next.desktopWidgets),
        .lockscreenWidgets = !lockscreenWidgetsConfigEqual(prev.lockscreenWidgets, next.lockscreenWidgets),
        .wallpaper = !(prev.wallpaper == next.wallpaper),
        .backdrop = !(prev.backdrop == next.backdrop),
        .lockscreen = !(prev.lockscreen == next.lockscreen),
        .dock = !(prev.dock == next.dock),
        .shell = !(prev.shell == next.shell),
        .osd = !(prev.osd == next.osd),
        .notification = !(prev.notification == next.notification),
        .weather = !(prev.weather == next.weather),
        .calendar = !(prev.calendar == next.calendar),
        .system = !(prev.system == next.system),
        .audio = !(prev.audio == next.audio),
        .brightness = !(prev.brightness == next.brightness),
        .battery = !(prev.battery == next.battery),
        .bluetooth = !(prev.bluetooth == next.bluetooth),
        .keybinds = !keybindsConfigEqual(prev.keybinds, next.keybinds),
        .nightlight = !(prev.nightlight == next.nightlight),
        .location = !(prev.location == next.location),
        .idle = !(prev.idle == next.idle),
        .hooks = !(prev.hooks == next.hooks),
        .theme = !(prev.theme == next.theme),
        .controlCenter = !(prev.controlCenter == next.controlCenter),
        .plugins = !pluginsConfigEqual(prev.plugins, next.plugins),
        .hotCorners = !(prev.hotCorners == next.hotCorners),
        .storage = !(prev.storage == next.storage),
        .accessibility = !(prev.accessibility == next.accessibility),
    };
  }

} // namespace noctalia::config
