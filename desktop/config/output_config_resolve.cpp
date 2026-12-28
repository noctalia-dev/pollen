#include "config/output_config_resolve.h"

#include "config/schema/ranges.h"
#include "core/log.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>

namespace pollen::desktop::config {

  namespace {
    constexpr Logger kLog("config");
  } // namespace

  std::int32_t resolveScreenFrameThickness(const ShellConfig::ScreenFrameConfig& frame, const WaylandOutput& output) {
    for (const auto& ovr : frame.monitorOverrides) {
      if (outputMatchesSelector(ovr.match, output)) {
        return ovr.thickness.value_or(frame.thickness);
      }
    }
    return frame.thickness;
  }

  void applyBarMonitorOverride(BarConfig& resolved, const BarMonitorOverride& ovr) {
    resolved.monitorName = ovr.name;
    resolved.widgetOverrides = ovr.widgets;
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
    if (ovr.layer) {
      resolved.layer = *ovr.layer;
    }
    if (ovr.thickness) {
      resolved.thickness = *ovr.thickness;
    }
    if (ovr.fitContent) {
      resolved.fitContent = *ovr.fitContent;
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
    if (ovr.widgetBackgroundThickness) {
      resolved.widgetBackgroundThickness = *ovr.widgetBackgroundThickness;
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
    resolved.font.family = ovr.font.family.value_or(resolved.font.family);
    resolved.font.scale = ovr.font.scale.value_or(resolved.font.scale);
    resolved.font.weight = ovr.font.weight.value_or(resolved.font.weight);
    resolved.font.italic = ovr.font.italic.value_or(resolved.font.italic);
    if (ovr.widgetBackgroundEnabled) {
      resolved.widgetBackgroundEnabled = *ovr.widgetBackgroundEnabled;
    }
    if (ovr.widgetBackgroundColor) {
      resolved.widgetBackgroundColor = *ovr.widgetBackgroundColor;
    }
    if (ovr.widgetBackgroundBorderSpecified) {
      resolved.widgetBackgroundBorderSpecified = true;
      resolved.widgetBackgroundBorderColor = ovr.widgetBackgroundBorderColor;
    }
    if (ovr.widgetBackgroundForeground) {
      resolved.widgetBackgroundForeground = *ovr.widgetBackgroundForeground;
    }
    if (ovr.widgetColor) {
      resolved.widgetColor = *ovr.widgetColor;
    }
    if (ovr.widgetIconColor) {
      resolved.widgetIconColor = *ovr.widgetIconColor;
    }
    if (ovr.groups) {
      resolved.groups = *ovr.groups;
    }
    if (ovr.widgetBackgroundPadding) {
      resolved.widgetBackgroundPadding = std::clamp(static_cast<float>(*ovr.widgetBackgroundPadding), 0.0F, 48.0F);
    }
    if (ovr.widgetBackgroundRadius.has_value()) {
      resolved.widgetBackgroundRadius = std::clamp(*ovr.widgetBackgroundRadius, 0.0, 80.0);
    }
    if (ovr.widgetBackgroundOpacity) {
      resolved.widgetBackgroundOpacity = std::clamp(static_cast<float>(*ovr.widgetBackgroundOpacity), 0.0F, 1.0F);
    }
    if (ovr.widgetBackgroundBorderWidth) {
      resolved.widgetBackgroundBorderWidth = pollen::desktop::config::schema::applyRange(
          *ovr.widgetBackgroundBorderWidth, pollen::desktop::config::schema::kBarWidgetBackgroundBorderWidthRange
      );
    }
    if (ovr.hoverHighlight) {
      resolved.hoverHighlight = *ovr.hoverHighlight;
    }
    if (ovr.showTooltip) {
      resolved.showTooltip = *ovr.showTooltip;
    }
    if (ovr.emptySpace.actions) {
      for (const auto& [gesture, action] : *ovr.emptySpace.actions) {
        resolved.emptySpace.actions.insert_or_assign(gesture, action);
      }
    }
    if (ovr.emptySpace.clickThrough) {
      resolved.emptySpace.clickThrough = *ovr.emptySpace.clickThrough;
    }
  }

  const BarMonitorOverride* matchingBarOverride(const BarConfig& base, const WaylandOutput& output) {
    for (const auto& ovr : base.monitorOverrides) {
      if (outputMatchesSelector(ovr.match, output)) {
        return &ovr;
      }
    }
    return nullptr;
  }

  BarConfig resolveForOutput(const BarConfig& base, const ShellConfig& shell, const WaylandOutput& output) {
    BarConfig resolved = base;

    if (const auto* ovr = matchingBarOverride(base, output)) {
      kLog.debug(
          "monitor override \"{}\" matched output {} ({})", ovr->match, output.connectorName, output.description
      );
      applyBarMonitorOverride(resolved, *ovr);
    }

    const bool vertical = resolved.position == "left" || resolved.position == "right";
    const std::int32_t mainAxis = vertical ? output.effectiveLogicalHeight() : output.effectiveLogicalWidth();
    // Both ends share this output. A fixed pixel margin can fit one monitor but consume another.
    constexpr auto maxInset =
        LengthSpec::fromPercent(static_cast<std::int32_t>(*schema::kBarMarginEndsPercentRange.max));
    resolved.marginEnds =
        LengthSpec::fromPixels(std::clamp(resolved.marginEnds.resolve(mainAxis), 0, maxInset.resolve(mainAxis)));

    // Surfaces are whole pixels. A bar touching the frame or the screen edge has no outline on that side.
    resolved.outlineInner = static_cast<std::int32_t>(std::ceil(shell.material.outlineWidth));
    const bool joined = std::max(0, resolved.marginEdge) <= resolveScreenFrameThickness(shell.screenFrame, output);
    resolved.outlineOuter = joined ? 0 : resolved.outlineInner;
    return resolved;
  }

} // namespace pollen::desktop::config
