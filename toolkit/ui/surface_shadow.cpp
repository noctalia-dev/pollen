#include "ui/surface_shadow.h"

#include "render/core/color.h"

#include <algorithm>

namespace surface_shadow {

  MaskStyle maskStyle(const ShadowStyle& shadow) noexcept {
    return {
        .tint = rgba(0.0F, 0.0F, 0.0F, std::clamp(shadow.alpha, 0.0F, 1.0F)),
        .offset = shadowDirectionOffset(shadow.direction)
    };
  }

} // namespace surface_shadow
