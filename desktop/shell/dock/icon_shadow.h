#pragma once

#include "render/core/image_decoder.h"

namespace shell::dock {

  constexpr int kIconShadowPadding = 6;
  constexpr int kIconShadowOffsetY = 2;

  [[nodiscard]] LoadedImageFile makeIconShadow(const LoadedImageFile& source, int iconSize, int density);

} // namespace shell::dock
