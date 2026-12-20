#pragma once

#include <cstdint>

struct RgbaImage;

namespace capture {
  // Rotates and flips `image` in place by a wl_output transform.
  void applyOutputTransform(RgbaImage& image, std::int32_t transform);
} // namespace capture
