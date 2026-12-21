#pragma once

#include "icons/app_icon.h"

namespace shell::dock {

  constexpr int kIconShadowPadding = 6;
  constexpr int kIconShadowOffsetY = 2;

  // Both extents are in buffer pixels at peak magnification.
  [[nodiscard]] ToplevelIconPixels makeIconShadow(const ToplevelIconPixels& source, int size, int pad);

} // namespace shell::dock
