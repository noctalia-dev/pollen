#pragma once

#include "config/types/bar.h"

#include <algorithm>
#include <cstdint>

// Auto-hide keeps the pointer trigger at the screen edge by moving the edge gap
// into the surface. Layer-shell adds only the external margin to the zone.
inline std::int32_t barAutoHideEdgeGutter(const BarConfig& bar) noexcept {
  return bar.isAutoHideEnabled() ? std::max(0, bar.marginEdge) : 0;
}

inline std::int32_t barEdgeLayerMargin(const BarConfig& bar) noexcept {
  return bar.isAutoHideEnabled() ? 0 : std::max(0, bar.marginEdge);
}

inline std::int32_t reservedBarExclusiveZone(const BarConfig& bar) noexcept {
  return bar.bodyThickness() + barAutoHideEdgeGutter(bar) + std::max(0, bar.marginOppositeEdge);
}

/// Distance from the output edge to the reserved edge that attached panels anchor against.
inline std::int32_t reservedBarEdgeDistance(const BarConfig& bar) noexcept {
  return reservedBarExclusiveZone(bar) + barEdgeLayerMargin(bar);
}

/// Whether the bar should publish a non-zero layer-shell exclusive zone right now.
/// With auto_hide_reserve_space enabled, reserve_space applies only while the bar is shown.
inline bool
barShouldReserveExclusiveZone(const BarConfig& barConfig, bool ipcLayoutReleased, bool contentVisuallyShown) noexcept {
  if (ipcLayoutReleased || !barConfig.reserveSpace) {
    return false;
  }
  if (barConfig.isAutoHideEnabled() && barConfig.autoHideReserveSpace) {
    return contentVisuallyShown;
  }
  return true;
}
