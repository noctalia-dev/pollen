#pragma once

#include "render/core/color.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace shell {
  inline std::uint32_t materialColor(Color color) {
    const auto byte = [](float value) {
      return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    };
    return byte(color.r) << 24U | byte(color.g) << 16U | byte(color.b) << 8U | byte(color.a);
  }
} // namespace shell

// Protocol edge order: the reveal travels away from the named edge.
enum class AttachedRevealDirection : std::uint8_t {
  Down,
  Up,
  Right,
  Left,
};

namespace attached_panel {

  inline AttachedRevealDirection revealDirection(std::string_view barPosition) {
    if (barPosition == "bottom") {
      return AttachedRevealDirection::Up;
    }
    if (barPosition == "left") {
      return AttachedRevealDirection::Right;
    }
    if (barPosition == "right") {
      return AttachedRevealDirection::Left;
    }
    return AttachedRevealDirection::Down;
  }

} // namespace attached_panel
