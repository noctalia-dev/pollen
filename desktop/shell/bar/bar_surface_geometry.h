#pragma once

#include "shell/bar/bar_corner_shape.h"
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
  const auto shape = barConcaveShape(bar);
  const auto endMargin = [&](float inset) {
    return std::max(0, bar.marginEnds.px() - static_cast<int>(std::ceil(inset)));
  };
  const auto edge = barEdgeLayerMargin(bar);
  const auto extent = static_cast<std::uint32_t>(
      bar.thickness + barAutoHideEdgeGutter(bar) + std::max(inwardOutset, static_cast<int>(std::ceil(shape.innerBulge)))
  );
  BarSurfaceSpec spec;
  if (bar.position == "left" || bar.position == "right") {
    spec.surfaceWidth = extent;
    spec.marginTop = endMargin(shape.logicalInset.top);
    spec.marginBottom = endMargin(shape.logicalInset.bottom);
    (bar.position == "right" ? spec.marginRight : spec.marginLeft) = edge;
  } else {
    spec.surfaceHeight = extent;
    spec.marginLeft = endMargin(shape.logicalInset.left);
    spec.marginRight = endMargin(shape.logicalInset.right);
    (bar.position == "bottom" ? spec.marginBottom : spec.marginTop) = edge;
  }
  spec.exclusiveZone = bar.reserveSpace ? reservedBarExclusiveZone(bar) : 0;
  return spec;
}

// The body drives widget layout, input and material geometry. Corner flares occupy
// the rest of the surface, not the body's end margins or its reserved space.
inline InputRect barBodyRect(const BarConfig& bar, int width, int height) {
  const auto inset = barConcaveShape(bar).logicalInset;
  const int gutter = barAutoHideEdgeGutter(bar);
  if (bar.position == "left" || bar.position == "right") {
    const int x = bar.position == "right" ? width - gutter - bar.thickness : gutter;
    const int y = static_cast<int>(std::ceil(inset.top));
    return {x, y, bar.thickness, height - y - static_cast<int>(std::ceil(inset.bottom))};
  }
  const int x = static_cast<int>(std::ceil(inset.left));
  const int y = bar.position == "bottom" ? height - gutter - bar.thickness : gutter;
  return {x, y, width - x - static_cast<int>(std::ceil(inset.right)), bar.thickness};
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
