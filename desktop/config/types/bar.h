#pragma once

#include "config/color_spec.h"
#include "config/config_limits.h"
#include "config/types/enum_option.h"
#include "config/widget_setting_value.h"
#include "pollen-desktop-ipc/bar.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Direction hidden accordion members unfold relative to the always-visible first member, along the
// bar lane's main axis.
enum class BarAccordionDirection : std::uint8_t { End = 0, Start = 1 };

enum class BarAutoHide : std::uint8_t {
  Off,
  On,    // slide out when the pointer leaves; reveal on edge approach
  Smart, // hide while the active workspace has windows; show when it is empty
};

// Shared defaults for hover reveals in the bar (group accordion and widget peek).
inline constexpr std::int32_t kBarRevealDelayMs = 100;
inline constexpr std::int32_t kBarRevealDurationMs = static_cast<std::int32_t>(Style::animNormal);

// A group: an ordered set of member widgets sharing one background and style. `id` is opaque and
// auto-generated. A group appears in a bar lane as a single token (see makeGroupToken); its
// members live inside the group, not loose in the lane.
struct BarGroup {
  std::string id;
  std::vector<std::string> members; // ordered member widget references
  bool enabled = true;
  bool backgroundEnabled = true;
  // Unset style fields inherit the bar on the current output, even when its default is off.
  std::optional<ColorSpec> fill;
  // An explicit empty border_color suppresses the inherited outline.
  bool borderSpecified = false;
  std::optional<ColorSpec> border;
  // Outline thickness in logical pixels before content-scale; only drawn when `border` is set.
  std::optional<float> borderWidth;
  std::optional<ColorSpec> foreground;
  std::optional<float> padding;
  std::optional<float> radius;
  std::optional<float> opacity;
  // Collapse the group to its first member; hovering the background reveals the rest inline.
  bool accordion = false;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  // Unfold animation time in milliseconds; unset means kBarRevealDurationMs.
  std::optional<std::int32_t> accordionDurationMs;
  // Hover time in milliseconds before unfolding starts; unset means kBarRevealDelayMs, 0 reacts at once.
  std::optional<std::int32_t> accordionDelayMs;
  // Gap between members inside the background, in logical pixels; unset inherits the bar's widget_spacing.
  std::optional<std::int32_t> widgetSpacing;

  bool operator==(const BarGroup&) const = default;
};

bool isGroupToken(std::string_view laneEntry);
std::string groupTokenId(std::string_view laneEntry);
std::string makeGroupToken(std::string_view groupId);

// A length along one axis: logical pixels, or a whole percentage of the axis length. TOML spells
// pixels as an integer (`100`) and a percentage as a string (`"10%"`).
struct LengthSpec {
  enum class Unit : std::uint8_t { Pixels, Percent };

  std::int32_t value = 0;
  Unit unit = Unit::Pixels;

  static constexpr LengthSpec fromPixels(std::int32_t px) noexcept { return {px, Unit::Pixels}; }
  static constexpr LengthSpec fromPercent(std::int32_t pct) noexcept { return {pct, Unit::Percent}; }

  // Logical pixels for an axis `axisLength` logical pixels long.
  constexpr std::int32_t resolve(std::int32_t axisLength) const noexcept {
    if (unit == Unit::Pixels) {
      return value;
    }
    return static_cast<std::int32_t>(static_cast<std::int64_t>(axisLength) * value / 100);
  }

  // Pixel value of a length already resolved against its axis. An unresolved percentage reads as 0.
  constexpr std::int32_t px() const noexcept { return unit == Unit::Pixels ? value : 0; }

  bool operator==(const LengthSpec&) const = default;
};

// Parses the string spelling of a percentage ("10%"); nullopt for anything else.
std::optional<LengthSpec> parsePercentLength(std::string_view text);
// Pixels as the bare number ("100"), percentages with a trailing '%' ("10%").
std::string formatLength(const LengthSpec& length);

struct BarEmptySpaceOverride {
  std::optional<std::unordered_map<std::string, std::string>> actions;
  std::optional<bool> clickThrough;

  bool operator==(const BarEmptySpaceOverride&) const = default;
};

// The `font` table of a bar, shared by its widgets.
struct BarFontConfig {
  BarFontConfig() = default; // as an aggregate, GCC 16 reports `family` as maybe-uninitialized in release builds
  std::string family;        // empty = inherit shell.font.family
  float scale = 1.0F;        // text-only multiplier on top of the bar's scale
  std::int32_t weight = 500; // CSS weight, 100 to 1000
  bool italic = false;

  bool operator==(const BarFontConfig&) const = default;
};

// The same table in a monitor override: an unset key inherits the bar's.
struct BarFontOverride {
  std::optional<std::string> family;
  std::optional<float> scale;
  std::optional<std::int32_t> weight;
  std::optional<bool> italic;

  bool operator==(const BarFontOverride&) const = default;
};

struct WidgetConfig {
  std::string type; // widget type (e.g. "clock", "spacer"); defaults to the entry name
  std::unordered_map<std::string, WidgetSettingValue> settings;
  std::unordered_map<std::string, WidgetSettingStringMap> tables;

  const WidgetSettingValue* findSetting(const std::string& key) const;
  std::string getString(const std::string& key, const std::string& fallback = {}) const;
  double getDouble(const std::string& key, double fallback = 0.0) const;
  bool getBool(const std::string& key, bool fallback = false) const;
  ColorSpec getColorSpec(const std::string& key, const ColorSpec& fallback, std::string_view context = {}) const;
  std::optional<ColorSpec> getOptionalColorSpec(const std::string& key, std::string_view context = {}) const;
  bool hasSetting(const std::string& key) const;

  bool operator==(const WidgetConfig&) const = default;
};

struct BarMonitorOverride {
  std::string match;
  std::string name; // TOML table key, independent of the output selector
  std::map<std::string, WidgetConfig> widgets;
  std::optional<std::string> position;
  std::optional<bool> enabled;
  std::optional<BarAutoHide> autoHide;
  std::optional<std::int32_t> autoHideDelayMs;
  std::optional<bool> autoHideReserveSpace;
  std::optional<bool> showOnWorkspaceSwitch;
  std::optional<bool> reserveSpace;
  std::optional<std::string> layer; // top | overlay | auto
  std::optional<std::int32_t> thickness;
  std::optional<bool> fitContent;
  std::optional<std::int32_t> radius;
  std::optional<std::int32_t> radiusTopLeft;
  std::optional<std::int32_t> radiusTopRight;
  std::optional<std::int32_t> radiusBottomLeft;
  std::optional<std::int32_t> radiusBottomRight;
  std::optional<bool> concaveEdgeCorners;
  std::optional<LengthSpec> marginEnds;           // inset from each end of the bar along its main axis
  std::optional<std::int32_t> marginEdge;         // distance from the nearest screen edge (floats the bar when > 0)
  std::optional<std::int32_t> marginOppositeEdge; // extra reserved space on the inward side of the bar
  std::optional<std::int32_t> padding;            // main-axis padding from bar edges to start/end sections
  std::optional<std::int32_t> widgetSpacing;      // gap between widgets within a section
  std::optional<float> widgetBackgroundThickness; // background cross-size as a fraction of bar thickness
  std::optional<float> scale;
  BarFontOverride font;
  std::optional<std::vector<std::string>> startWidgets;
  std::optional<std::vector<std::string>> centerWidgets;
  std::optional<std::vector<std::string>> endWidgets;
  std::optional<bool> widgetBackgroundEnabled;
  std::optional<ColorSpec> widgetBackgroundColor;
  bool widgetBackgroundBorderSpecified = false;
  std::optional<ColorSpec> widgetBackgroundBorderColor;
  std::optional<ColorSpec> widgetBackgroundForeground;
  std::optional<ColorSpec> widgetColor;
  std::optional<ColorSpec> widgetIconColor;
  std::optional<std::vector<BarGroup>> groups;
  std::optional<double> widgetBackgroundPadding;
  std::optional<double> widgetBackgroundRadius;
  std::optional<double> widgetBackgroundOpacity;
  std::optional<float> widgetBackgroundBorderWidth;
  std::optional<bool> hoverHighlight;
  std::optional<bool> showTooltip;
  BarEmptySpaceOverride emptySpace;

  bool operator==(const BarMonitorOverride&) const = default;
};

struct BarEmptySpaceConfig {
  // Gesture -> action bindings for the parts of the bar no widget covers. Same grammar as widget
  // actions; see widget_action.h.
  std::unordered_map<std::string, std::string> actions;
  // Shrink the bar's input region to its widget sections so clicks on the rest of the bar reach
  // the window below. The empty space then takes no input, so its actions never fire.
  bool clickThrough = false;

  bool operator==(const BarEmptySpaceConfig&) const = default;
};

struct BarConfig {
  // Gesture -> action bindings applied to every widget on this bar, overriding widget-type
  // defaults and overridden in turn by `[widget.<name>.actions]`. See widget_action.h.
  std::unordered_map<std::string, std::string> actions;
  std::string name = "default";
  std::string position = "top";
  bool enabled = true;
  BarAutoHide autoHide = BarAutoHide::Off;
  std::int32_t autoHideDelayMs = 0;  // wait before hiding; pointer exits use pointerHideDelayMs()
  bool autoHideReserveSpace = false; // with auto_hide: reserve layout only while the bar is visible
  bool showOnWorkspaceSwitch = true; // with auto_hide: briefly reveal when the active workspace changes

  constexpr bool isAutoHideEnabled() const noexcept { return autoHide != BarAutoHide::Off; }
  // The floor lets a pointer travelling along the screen edge drift off it without reversing the slide.
  constexpr std::int32_t pointerHideDelayMs() const noexcept { return autoHideDelayMs > 120 ? autoHideDelayMs : 120; }
  bool reserveSpace = true;  // reserve compositor exclusive zone; applies with or without auto_hide
  std::string layer = "top"; // top | overlay | auto; auto promotes while an attached panel is open
  std::int32_t thickness = Style::barThicknessDefault;
  // Room for the shared outline outside `thickness`, on the desktop and screen edge sides. Not config keys:
  // resolveForOutput derives them from the shell material and frame.
  std::int32_t outlineInner = 0;
  std::int32_t outlineOuter = 0;
  constexpr std::int32_t bodyThickness() const noexcept { return thickness + outlineInner + outlineOuter; }
  bool fitContent = false;
  std::int32_t radius = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusTopLeft = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusTopRight = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusBottomLeft = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusBottomRight = static_cast<std::int32_t>(Style::radiusXl);
  bool concaveEdgeCorners = true;
  // Inset from each end of the bar along its main axis. ConfigService::resolveForOutput turns a percentage
  // into pixels of the output's main axis, so per-output configs always hold pixels.
  LengthSpec marginEnds = LengthSpec::fromPixels(100);
  std::int32_t marginEdge = 0;             // distance from the nearest screen edge (floats the bar when > 0)
  std::int32_t marginOppositeEdge = 0;     // extra reserved space on the inward side of the bar
  std::int32_t padding = 14;               // main-axis padding from bar edges to start/end sections
  std::int32_t widgetSpacing = 6;          // gap between widgets within a section
  float widgetBackgroundThickness = 0.76F; // background cross-size as a fraction of bar thickness
  float scale = 1.0F;                      // content scale multiplier for glyphs and text
  BarFontConfig font;
  std::vector<std::string> startWidgets = {"launcher", "wallpaper", "workspaces"};
  std::vector<std::string> centerWidgets = {"clock"};
  std::vector<std::string> endWidgets = {"media",   "tray",           "notifications", "clipboard",
                                         "network", "bluetooth",      "volume",        "brightness",
                                         "battery", "control-center", "session"};
  // Default for ungrouped widgets without an explicit `background` toggle.
  bool widgetBackgroundEnabled = false;
  ColorSpec widgetBackgroundColor = colorSpecFromRole(ColorRole::SurfaceContainer);
  // When set, bar widgets with backgrounds use this for icon + primary label color unless overridden per widget.
  std::optional<ColorSpec> widgetBackgroundForeground;
  // Default primary label color for all widgets on this bar (same as per-widget `color`); per-widget `color`
  // overrides.
  std::optional<ColorSpec> widgetColor;
  // Default icon color for all widgets on this bar (same as per-widget `color`); per-widget `color`
  // overrides.
  std::optional<ColorSpec> widgetIconColor;
  std::vector<BarGroup> groups;
  // Inner padding between background edge and widget content (logical px), multiplied by widget content scale on the
  // bar.
  float widgetBackgroundPadding = Style::barWidgetBackgroundPadding;
  // Background corner radius in logical pixels before content-scale; unset means automatic pill radius.
  std::optional<double> widgetBackgroundRadius;
  // Background opacity multiplier (0.0–1.0).
  float widgetBackgroundOpacity = 1.0F;
  // True when `border_color` appears under `[bar.*.widget_background]` (empty value = no outline for widgets that
  // inherit border).
  bool widgetBackgroundBorderSpecified = false;
  std::optional<ColorSpec> widgetBackgroundBorderColor;
  // Background outline thickness in logical pixels before content-scale; only drawn when a border color is set.
  float widgetBackgroundBorderWidth = Style::borderWidth;
  // Soft tint of a widget's foreground color over the widget under the pointer (per member in groups).
  bool hoverHighlight = true;
  // Default for the per-widget `show_tooltip`; widgets on this bar show hover tooltips unless overridden.
  bool showTooltip = true;
  BarEmptySpaceConfig emptySpace;
  std::vector<BarMonitorOverride> monitorOverrides;
  // Only populated on a resolved bar. Widget types and unset fields stay shared.
  std::string monitorName;
  std::map<std::string, WidgetConfig> widgetOverrides;

  bool operator==(const BarConfig&) const = default;
};

constexpr EnumOption<BarAutoHide> kBarAutoHideModes[] = {
    {BarAutoHide::Off, pollen::desktop::ipc::kAutoHideOff, "settings.options.off"},
    {BarAutoHide::On, pollen::desktop::ipc::kAutoHideOn, "settings.options.on"},
    {BarAutoHide::Smart, pollen::desktop::ipc::kAutoHideSmart, "settings.options.smart"},
};

constexpr EnumOption<BarAccordionDirection> kBarAccordionDirections[] = {
    {BarAccordionDirection::End, pollen::desktop::ipc::group::end, "settings.options.accordion-direction.end"},
    {BarAccordionDirection::Start, pollen::desktop::ipc::group::start, "settings.options.accordion-direction.start"},
};
