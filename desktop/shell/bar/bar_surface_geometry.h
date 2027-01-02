#pragma once

#include "render/core/render_styles.h"
#include "shell/bar/bar_reserved_zone.h"
#include "ui/style.h"
#include "wayland/surface.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

struct BarSurfaceSpec {
  std::int32_t marginTop = 0;
  std::int32_t marginRight = 0;
  std::int32_t marginBottom = 0;
  std::int32_t marginLeft = 0;
  std::uint32_t surfaceWidth = 0;
  std::uint32_t surfaceHeight = 0;
  std::int32_t exclusiveZone = 0;
};

inline Radii barCornerRadii(const BarConfig& bar) noexcept {
  const float base = bar.radius ? static_cast<float>(*bar.radius) : Style::scaledRadiusXl();
  const auto corner = [base](const auto& value) { return value ? static_cast<float>(*value) : base; };
  return {
      corner(bar.radiusTopLeft), corner(bar.radiusTopRight), corner(bar.radiusBottomRight), corner(bar.radiusBottomLeft)
  };
}

inline BarSurfaceSpec computeBarSurfaceSpec(const BarConfig& bar, int inwardOutset = 0) {
  const auto edge = barEdgeLayerMargin(bar);
  // Auto-hide needs the whole edge. Inset the body instead of the surface (dock_geometry_test).
  const int ends = bar.isAutoHideEnabled() ? 0 : bar.marginEnds.px();
  const auto extent =
      static_cast<std::uint32_t>(bar.bodyThickness() + barAutoHideEdgeGutter(bar) + std::max(0, inwardOutset));
  BarSurfaceSpec spec;
  if (bar.position == "left" || bar.position == "right") {
    spec.surfaceWidth = extent;
    spec.marginTop = spec.marginBottom = ends;
    (bar.position == "right" ? spec.marginRight : spec.marginLeft) = edge;
  } else {
    spec.surfaceHeight = extent;
    spec.marginLeft = spec.marginRight = ends;
    (bar.position == "bottom" ? spec.marginBottom : spec.marginTop) = edge;
  }
  spec.exclusiveZone = bar.reserveSpace ? reservedBarExclusiveZone(bar) : 0;
  return spec;
}

// The body drives input and material geometry. It includes the outline around the widgets.
inline InputRect barBodyRect(const BarConfig& bar, int width, int height) {
  const int gutter = barAutoHideEdgeGutter(bar);
  const int ends = bar.isAutoHideEnabled() ? bar.marginEnds.px() : 0;
  const int thickness = bar.bodyThickness();
  if (bar.position == "left" || bar.position == "right") {
    const int x = bar.position == "right" ? width - gutter - thickness : gutter;
    return {x, ends, thickness, std::max(0, height - 2 * ends)};
  }
  const int y = bar.position == "bottom" ? height - gutter - thickness : gutter;
  return {ends, y, std::max(0, width - 2 * ends), thickness};
}

// Measure from the configured surface each time, never the previous fitted body.
inline InputRect fittedBarBody(InputRect available, bool vertical, float naturalMain) {
  if (naturalMain <= 0.0F) {
    return {};
  }
  int& extent = vertical ? available.height : available.width;
  int& origin = vertical ? available.y : available.x;
  const int fitted = std::min(extent, static_cast<int>(std::ceil(naturalMain)));
  origin += (extent - fitted) / 2;
  extent = fitted;
  return available;
}
