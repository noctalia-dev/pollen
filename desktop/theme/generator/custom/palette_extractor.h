#pragma once

#include "theme/generator/color.h"
#include "theme/scheme.h"

#include <cstdint>
#include <vector>

namespace pollen::desktop::theme::custom {

  // Downsample an RGB image, cluster in Lab space, and score seeds for the given custom scheme.
  std::vector<Color> extractPalette(const std::vector<uint8_t>& rgb112, Scheme scheme, int k = 5);

} // namespace pollen::desktop::theme::custom
