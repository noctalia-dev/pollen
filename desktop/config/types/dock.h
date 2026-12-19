#pragma once

#include "config/color_spec.h"
#include "config/config_limits.h"
#include "config/types/enum_option.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class DockEdge : std::uint8_t {
  Top = 0,
  Bottom = 1,
  Left = 2,
  Right = 3,
};

constexpr EnumOption<DockEdge> kDockEdges[] = {
    {DockEdge::Top, "top", "settings.options.edge.top"},
    {DockEdge::Bottom, "bottom", "settings.options.edge.bottom"},
    {DockEdge::Left, "left", "settings.options.edge.left"},
    {DockEdge::Right, "right", "settings.options.edge.right"},
};

enum class DockLauncherPosition : std::uint8_t {
  None = 0,
  Start = 1,
  End = 2,
};

constexpr EnumOption<DockLauncherPosition> kDockLauncherPositions[] = {
    {DockLauncherPosition::None, "none", "settings.options.dock-launcher-position.none"},
    {DockLauncherPosition::Start, "start", "settings.options.dock-launcher-position.start"},
    {DockLauncherPosition::End, "end", "settings.options.dock-launcher-position.end"},
};

struct DockMonitorOverride {
  // tableName is the TOML subtable key; match may be overridden explicitly.
  std::string tableName;
  std::string match;
  std::optional<bool> enabled;
  std::optional<DockEdge> position;
  std::optional<bool> activeMonitorOnly;
  std::optional<std::int32_t> iconSize;
  std::optional<bool> iconShadow;
  std::optional<float> iconSaturation;
  std::optional<bool> colorizeIcons;
  std::optional<std::int32_t> mainAxisPadding;
  std::optional<std::int32_t> crossAxisPadding;
  std::optional<std::int32_t> itemSpacing;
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
  std::optional<std::int32_t> marginEnds;
  std::optional<std::int32_t> marginEdge;
  std::optional<bool> shadow;
  std::optional<bool> showRunning;
  std::optional<bool> autoHide;
  std::optional<bool> smartAutoHide;
  std::optional<std::int32_t> autoHideRevealDelayMs;
  std::optional<std::string> layer;
  std::optional<bool> reserveSpace;
  std::optional<float> activeScale;
  std::optional<float> inactiveScale;
  std::optional<bool> magnification;
  std::optional<float> magnificationScale;
  std::optional<float> activeOpacity;
  std::optional<float> inactiveOpacity;
  std::optional<bool> showDots;
  std::optional<bool> showInstanceCount;
  std::optional<DockLauncherPosition> launcherPosition;
  std::optional<std::string> launcherIcon;
  std::optional<std::string> launcherCustomImage;
  std::optional<bool> launcherCustomImageColorize;
  std::optional<std::vector<std::string>> pinned;

  bool operator==(const DockMonitorOverride&) const = default;
};

struct DockConfig {
  bool enabled = false; // opt-in; dock is hidden by default
  DockEdge position = DockEdge::Bottom;
  bool activeMonitorOnly = false; // render only on preferred active output
  bool iconShadow = false;
  std::int32_t iconSize = 48;        // icon size in pixels (before ui_scale)
  std::int32_t mainAxisPadding = 16; // inner padding along the icon row (main axis)
  std::int32_t crossAxisPadding = 8; // inner padding perpendicular to the icon row
  std::int32_t itemSpacing = 6;      // gap between items
  float backgroundOpacity = 0.88F;
  bool compositorBlur = true;
  // Inside outline for the dock background.
  ColorSpec border = colorSpecFromRole(ColorRole::OutlineVariant);
  float borderWidth = 0.0F;
  std::int32_t radius = 16;                 // dock background corner radius
  std::int32_t radiusTopLeft = 16;          // dock background top-left corner radius
  std::int32_t radiusTopRight = 16;         // dock background top-right corner radius
  std::int32_t radiusBottomLeft = 16;       // dock background bottom-left corner radius
  std::int32_t radiusBottomRight = 16;      // dock background bottom-right corner radius
  bool concaveEdgeCorners = true;           // carve concave corners on the side that touches the screen edge
  std::int32_t marginEnds = 0;              // inset from each end of the dock along its main axis
  std::int32_t marginEdge = 0;              // distance from the nearest screen edge (floats the dock when > 0)
  bool shadow = true;                       // use the global shell shadow
  bool showRunning = true;                  // also show running apps not in pinned list
  bool autoHide = false;                    // slide out when not hovered (overlay mode)
  bool smartAutoHide = false;               // hide while the active workspace has windows; show when it is empty
  std::int32_t autoHideRevealDelayMs = 250; // pointer dwell on the edge strip before revealing; 0 reveals immediately
  std::string layer = "top";                // top | overlay

  constexpr bool isAutoHideEnabled() const noexcept { return autoHide || smartAutoHide; }
  bool reserveSpace = true;         // reserve compositor exclusive zone; applies with or without auto_hide
  float activeScale = 1.0F;         // focused app icon scale
  float inactiveScale = 0.85F;      // non-focused app icon scale
  bool magnification = true;        // magnify icons near the pointer (macOS-style)
  float magnificationScale = 1.45F; // max icon scale multiplier at the pointer center
  float activeOpacity = 1.0F;       // focused app icon opacity
  float inactiveOpacity = 0.85F;    // non-focused app icon opacity
  float iconSaturation = 1.0F;      // app icon saturation (0 = grayscale)
  bool colorizeIcons = false;
  bool showDots = false;         // show optional running window dots below app icons
  bool showInstanceCount = true; // show a badge with count when app has >1 window
  DockLauncherPosition launcherPosition = DockLauncherPosition::None;
  std::string launcherIcon = "grid-dots";   // Tabler glyph name
  std::string launcherCustomImage;          // image path; overrides launcherIcon glyph when set
  bool launcherCustomImageColorize = false; // tint the custom image with the icon color role
  std::vector<std::string> pinned;          // desktop entry IDs to always show
  std::vector<DockMonitorOverride> monitorOverrides;
  bool operator==(const DockConfig&) const = default;
};

DockConfig resolveDockMonitorOverride(const DockConfig& base, const DockMonitorOverride& override);
