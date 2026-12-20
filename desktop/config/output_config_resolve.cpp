#include "config/output_config_resolve.h"

#include "config/schema/ranges.h"
#include "core/log.h"
#include "wayland/wayland_connection.h"

#include <algorithm>

namespace pollen::desktop::config {

  namespace {
    constexpr Logger kLog("config");
  } // namespace

  BarConfig resolveForOutput(const BarConfig& base, const WaylandOutput& output) {
    BarConfig resolved = base;

    for (const auto& ovr : base.monitorOverrides) {
      if (!outputMatchesSelector(ovr.match, output)) {
        continue;
      }

      kLog.debug("monitor override \"{}\" matched output {} ({})", ovr.match, output.connectorName, output.description);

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
        resolved.widgetCapsuleBorderWidth = pollen::desktop::config::schema::applyRange(
            *ovr.widgetCapsuleBorderWidth, pollen::desktop::config::schema::kBarCapsuleBorderWidthRange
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
      break; // first match wins
    }

    const bool vertical = resolved.position == "left" || resolved.position == "right";
    const std::int32_t mainAxis = vertical ? output.effectiveLogicalHeight() : output.effectiveLogicalWidth();
    resolved.marginEnds = LengthSpec::fromPixels(resolved.marginEnds.resolve(mainAxis));
    return resolved;
  }

  DockConfig resolveForOutput(const DockConfig& base, const WaylandOutput& output) {
    for (const auto& ovr : base.monitorOverrides) {
      if (!outputMatchesSelector(ovr.match, output)) {
        continue;
      }

      kLog.debug(
          "dock monitor override \"{}\" matched output {} ({})", ovr.match, output.connectorName, output.description
      );

      return resolveDockMonitorOverride(base, ovr);
    }

    DockConfig resolved = base;
    resolved.monitorOverrides.clear();
    return resolved;
  }

} // namespace pollen::desktop::config
