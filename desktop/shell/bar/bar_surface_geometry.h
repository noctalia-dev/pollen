#pragma once

#include "shell/bar/bar_reserved_zone.h"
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

inline BarSurfaceSpec computeBarSurfaceSpec(const BarConfig& bar, int inwardOutset = 0) {
  const auto edge = barEdgeLayerMargin(bar);
  const auto extent =
      static_cast<std::uint32_t>(bar.bodyThickness() + barAutoHideEdgeGutter(bar) + std::max(0, inwardOutset));
  BarSurfaceSpec spec;
  if (bar.position == "left" || bar.position == "right") {
    spec.surfaceWidth = extent;
    spec.marginTop = spec.marginBottom = bar.marginEnds.px();
    (bar.position == "right" ? spec.marginRight : spec.marginLeft) = edge;
  } else {
    spec.surfaceHeight = extent;
    spec.marginLeft = spec.marginRight = bar.marginEnds.px();
    (bar.position == "bottom" ? spec.marginBottom : spec.marginTop) = edge;
  }
  spec.exclusiveZone = bar.reserveSpace ? reservedBarExclusiveZone(bar) : 0;
  return spec;
}

// The body drives input and material geometry. It includes the outline around the widgets.
inline InputRect barBodyRect(const BarConfig& bar, int width, int height) {
  const int gutter = barAutoHideEdgeGutter(bar);
  const int thickness = bar.bodyThickness();
  if (bar.position == "left" || bar.position == "right") {
    const int x = bar.position == "right" ? width - gutter - thickness : gutter;
    return {x, 0, thickness, height};
  }
  const int y = bar.position == "bottom" ? height - gutter - thickness : gutter;
  return {0, y, width, thickness};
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
