#pragma once

#include "config/color_spec.h"
#include "config/config_limits.h"
#include "config/types/enum_option.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Direction hidden accordion members unfold relative to the always-visible first member, along the
// bar lane's main axis.
enum class BarAccordionDirection : std::uint8_t { End = 0, Start = 1 };

// Shared defaults for hover reveals in the bar (capsule group accordion and widget peek).
inline constexpr std::int32_t kBarRevealDelayMs = 100;
inline constexpr std::int32_t kBarRevealDurationMs = static_cast<std::int32_t>(Style::animNormal);

// A capsule group: an ordered set of member widgets sharing one capsule + style. `id` is opaque and
// auto-generated. A group appears in a bar lane as a single token (see makeCapsuleGroupToken); its
// members live inside the group, not loose in the lane.
struct BarCapsuleGroupStyle {
  std::string id;
  std::vector<std::string> members; // ordered member widget references
  bool enabled = true;
  ColorSpec fill = colorSpecFromRole(ColorRole::SurfaceContainer);
  // True when `border` is explicitly present (empty value = no outline); mirrors bar/widget border semantics.
  bool borderSpecified = false;
  std::optional<ColorSpec> border;
  // Outline thickness in logical pixels before content-scale; only drawn when `border` is set.
  float borderWidth = Style::borderWidth;
  std::optional<ColorSpec> foreground;
  float padding = Style::barCapsulePadding;
  std::optional<float> radius;
  float opacity = 1.0F;
  // Collapse the group to its first member; hovering the capsule reveals the rest inline.
  bool accordion = false;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  // Unfold animation time in milliseconds; unset means kBarRevealDurationMs.
  std::optional<std::int32_t> accordionDurationMs;
  // Hover time in milliseconds before unfolding starts; unset means kBarRevealDelayMs, 0 reacts at once.
  std::optional<std::int32_t> accordionDelayMs;
  // Gap between members inside the capsule, in logical pixels; unset inherits the bar's widget_spacing.
  std::optional<std::int32_t> widgetSpacing;

  bool operator==(const BarCapsuleGroupStyle&) const = default;
};

// A lane entry referencing a capsule group is the literal "group:" prefix + the group id. The colon
// cannot appear in a widget instance id, so group tokens never collide with widget references.
inline constexpr std::string_view kCapsuleGroupTokenPrefix = "group:";
bool isCapsuleGroupToken(std::string_view laneEntry);
std::string capsuleGroupTokenId(std::string_view laneEntry);
std::string makeCapsuleGroupToken(std::string_view groupId);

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

struct BarDeadZoneOverride {
  std::optional<std::unordered_map<std::string, std::string>> actions;
  std::optional<bool> clickThrough;

  bool operator==(const BarDeadZoneOverride&) const = default;
};

struct BarMonitorOverride {
  std::string match;
  std::optional<std::string> position;
  std::optional<bool> enabled;
  std::optional<bool> autoHide;
  std::optional<std::int32_t> autoHideDelayMs;
  std::optional<bool> smartAutoHide;
  std::optional<bool> autoHideReserveSpace;
  std::optional<bool> showOnWorkspaceSwitch;
  std::optional<bool> reserveSpace;
  std::optional<std::string> layer; // top | overlay | auto
  std::optional<std::int32_t> thickness;
  std::optional<float> backgroundOpacity;
  std::optional<bool> compositorBlur;
  std::optional<ColorSpec> border;
  std::optional<float> borderWidth;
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
  std::optional<bool> shadow;                     // use the global shell shadow on this bar
  std::optional<bool> contactShadow;              // dark gradient between attached panel and bar
  std::optional<std::int32_t> panelOverlap;       // logical px the attached panel overlaps the bar edge (seam tuning)
  std::optional<float> capsuleThickness;          // capsule cross-size as a fraction of bar thickness
  std::optional<std::string> fontFamily;          // unset = inherit shell.font_family
  std::optional<float> scale;
  std::optional<float> fontScale;
  std::optional<std::vector<std::string>> startWidgets;
  std::optional<std::vector<std::string>> centerWidgets;
  std::optional<std::vector<std::string>> endWidgets;
  std::optional<bool> widgetCapsuleDefault;
  std::optional<ColorSpec> widgetCapsuleFill;
  bool widgetCapsuleBorderSpecified = false;
  std::optional<ColorSpec> widgetCapsuleBorder;
  std::optional<ColorSpec> widgetCapsuleForeground;
  std::optional<ColorSpec> widgetColor;
  std::optional<ColorSpec> widgetIconColor;
  std::optional<std::vector<BarCapsuleGroupStyle>> widgetCapsuleGroups;
  std::optional<double> widgetCapsulePadding;
  std::optional<double> widgetCapsuleRadius;
  std::optional<double> widgetCapsuleOpacity;
  std::optional<float> widgetCapsuleBorderWidth;
  std::optional<bool> hoverHighlight;
  std::optional<bool> showTooltip;
  BarDeadZoneOverride deadZone;

  bool isAutoHideEnabled(bool baseAutoHide, bool baseSmartAutoHide) const noexcept {
    return autoHide.value_or(baseAutoHide) || smartAutoHide.value_or(baseSmartAutoHide);
  }

  bool operator==(const BarMonitorOverride&) const = default;
};

struct BarDeadZoneConfig {
  // Gesture -> action bindings for the parts of the bar no widget covers. Same grammar as widget
  // actions; see widget_action.h.
  std::unordered_map<std::string, std::string> actions;
  // Shrink the bar's input region to its widget sections so clicks on the rest of the bar reach
  // the window below. The dead zone then takes no input, so its actions never fire.
  bool clickThrough = false;

  bool operator==(const BarDeadZoneConfig&) const = default;
};

struct BarConfig {
  // Gesture -> action bindings applied to every widget on this bar, overriding widget-type
  // defaults and overridden in turn by `[widget.<name>.actions]`. See widget_action.h.
  std::unordered_map<std::string, std::string> actions;
  std::string name = "default";
  std::string position = "top";
  bool enabled = true;
  bool autoHide = false;             // slide out when the pointer leaves; reveal on edge approach
  std::int32_t autoHideDelayMs = 0;  // wait after pointer leaves before hiding; 0 hides immediately
  bool smartAutoHide = false;        // hide while the active workspace has windows; show when it is empty
  bool autoHideReserveSpace = false; // with auto_hide/smart_auto_hide: reserve layout only while the bar is visible
  bool showOnWorkspaceSwitch = true; // with auto_hide: briefly reveal when the active workspace changes

  constexpr bool isAutoHideEnabled() const noexcept { return autoHide || smartAutoHide; }
  bool reserveSpace = true;  // reserve compositor exclusive zone; applies with or without auto_hide
  std::string layer = "top"; // top | overlay | auto; auto promotes while an attached panel is open
  std::int32_t thickness = Style::barThicknessDefault;
  float backgroundOpacity = 1.0F;
  bool compositorBlur = true;
  // Inside outline for the bar background; attached panels inherit the resolved values.
  ColorSpec border = colorSpecFromRole(ColorRole::OutlineVariant);
  float borderWidth = 0.0F;
  std::int32_t radius = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusTopLeft = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusTopRight = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusBottomLeft = static_cast<std::int32_t>(Style::radiusXl);
  std::int32_t radiusBottomRight = static_cast<std::int32_t>(Style::radiusXl);
  bool concaveEdgeCorners = true;
  // Inset from each end of the bar along its main axis. ConfigService::resolveForOutput turns a percentage
  // into pixels of the output's main axis, so per-output configs always hold pixels.
  LengthSpec marginEnds = LengthSpec::fromPixels(100);
  std::int32_t marginEdge = 0;         // distance from the nearest screen edge (floats the bar when > 0)
  std::int32_t marginOppositeEdge = 0; // extra reserved space on the inward side of the bar
  std::int32_t padding = 14;           // main-axis padding from bar edges to start/end sections
  std::int32_t widgetSpacing = 6;      // gap between widgets within a section
  bool shadow = true;                  // use the global shell shadow
  bool contactShadow = false;          // dark gradient between attached panel and bar
  // Logical px the attached panel overlaps the bar edge so their seam is hidden. The ideal value depends on the
  // compositor and the output's fractional scale (physical-pixel rounding), so it is exposed for per-bar/per-monitor
  // tuning. Negative values pull the panel away from the bar.
  std::int32_t panelOverlap = 1;
  float capsuleThickness = 0.76F; // capsule cross-size as a fraction of bar thickness
  float scale = 1.0F;             // content scale multiplier for glyphs and text
  float fontScale = 1.0F;         // font scale multiplier, independent of content scale
  int fontWeight = 500;           // primary label weight for bar widgets
  // Typeface for this bar's widgets; unset inherits shell.font_family. Per-widget `font_family` overrides.
  std::optional<std::string> fontFamily;
  std::vector<std::string> startWidgets = {"launcher", "wallpaper", "workspaces"};
  std::vector<std::string> centerWidgets = {"clock"};
  std::vector<std::string> endWidgets = {"media",   "tray",           "notifications", "clipboard",
                                         "network", "bluetooth",      "volume",        "brightness",
                                         "battery", "control-center", "session"};
  // When true, widgets on this bar use a capsule unless `[widget.*] capsule = false`.
  bool widgetCapsuleDefault = false;
  ColorSpec widgetCapsuleFill = colorSpecFromRole(ColorRole::SurfaceContainer);
  // When set, bar widgets with capsules use this for icon + primary label color unless overridden per widget.
  std::optional<ColorSpec> widgetCapsuleForeground;
  // Default primary label color for all widgets on this bar (same as per-widget `color`); per-widget `color`
  // overrides.
  std::optional<ColorSpec> widgetColor;
  // Default icon color for all widgets on this bar (same as per-widget `color`); per-widget `color`
  // overrides.
  std::optional<ColorSpec> widgetIconColor;
  std::vector<BarCapsuleGroupStyle> widgetCapsuleGroups;
  // Inner padding between capsule edge and widget content (logical px), multiplied by widget content scale on the bar.
  float widgetCapsulePadding = Style::barCapsulePadding;
  // Capsule corner radius in logical pixels before content-scale; unset means automatic pill radius.
  std::optional<double> widgetCapsuleRadius;
  // Capsule background opacity multiplier (0.0–1.0).
  float widgetCapsuleOpacity = 1.0F;
  // True when `capsule_border` appears under `[bar.*]` (empty value = no outline for widgets that inherit border).
  bool widgetCapsuleBorderSpecified = false;
  std::optional<ColorSpec> widgetCapsuleBorder;
  // Capsule outline thickness in logical pixels before content-scale; only drawn when a border color is set.
  float widgetCapsuleBorderWidth = Style::borderWidth;
  // Soft tint of a widget's foreground color over the widget under the pointer (per member in capsule groups).
  bool hoverHighlight = true;
  // Default for the per-widget `show_tooltip`; widgets on this bar show hover tooltips unless overridden.
  bool showTooltip = true;
  BarDeadZoneConfig deadZone;
  std::vector<BarMonitorOverride> monitorOverrides;

  bool operator==(const BarConfig&) const = default;
};

constexpr EnumOption<BarAccordionDirection> kBarAccordionDirections[] = {
    {BarAccordionDirection::End, "end", "settings.options.accordion-direction.end"},
    {BarAccordionDirection::Start, "start", "settings.options.accordion-direction.start"},
};
