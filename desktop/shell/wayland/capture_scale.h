#pragma once

#include "render/core/image_resize.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace window_capture {
  // Umbriel uses wl_fixed_t. Zero restores native scale, so even the
  // smallest thumbnail needs at least one unit (see dock_geometry_test).
  constexpr std::int32_t native = 256;

  inline std::int32_t scaleFor(double width, double height, ImageExtent limit, std::int32_t current = native) {
    if (width <= 0 || height <= 0) {
      return current;
    }
    // Rendering straight to thumbnail size drops thin strokes. Prefer a half-size
    // capture, keeping 2–4 samples per axis for the final filtered resize.
    const double fit = current * std::min(limit.width / width, limit.height / height);
    const double target = std::clamp(native * 0.5, 2 * fit, 4 * fit);
    const auto factor = static_cast<std::int32_t>(std::clamp(std::ceil(target), 1.0, static_cast<double>(native)));
    // The compositor rounds buffer extents up to whole pixels. Avoid a second
    // request when that puts our estimate one fixed-point step below the first.
    return factor == current - 1 ? current : factor;
  }
} // namespace window_capture
