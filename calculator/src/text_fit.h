#pragma once

#include "render/core/renderer.h"

#include <algorithm>
#include <cmath>

namespace calc {
  // Start at the preferred size on every resize. Hinting rounds individual
  // digits, so check the measured result again after fitting a long value.
  inline TextFont
  fitText(Renderer& renderer, std::string_view text, TextFont font, float width, float height, float minimum = 5.F) {
    while (font.size > minimum) {
      const auto metrics = renderer.measureText(text, font);
      const auto fit =
          std::min(width / std::max(metrics.width, 1.F), height / std::max(metrics.bottom - metrics.top, 1.F));
      if (fit >= 1.F) {
        break;
      }
      font.size = std::max(minimum, std::min(font.size - 0.5F, std::floor(font.size * fit)));
    }
    return font;
  }
} // namespace calc
