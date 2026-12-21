#include "shell/bar/widgets/dock/geometry.h"

#include "shell/bar/widgets/dock/icon_shadow.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace shell::dock {
  Metrics metrics(const DockWidgetOptions& options, float thickness, float scale, float capsuleFraction, float border) {
    using pollen::desktop::ipc::dock::Appearance;
    const float nest = options.grouped() ? Style::borderWidth * scale + std::max(1.F, std::round(scale)) : 0.F;
    const float cross = std::max(1.F, std::round(thickness * capsuleFraction) - 2 * (border * scale + nest));
    const bool magnified =
        options.appearance == Appearance::Magnified || (options.appearance == Appearance::Auto && cross >= 48.F);
    if (!magnified) {
      const float icon = std::max(1.F, std::min(std::round(Style::baseGlyphSize * scale), cross - 4));
      return {cross, icon, icon + 2 * std::round(Style::spaceXs * scale), 0, 0, false};
    }
    const float icon = std::max(1.F, std::min({std::round(.75F * cross), std::round(48 * scale), 128.F}));
    const float peak = options.magnificationScale;
    const float shadow =
        options.iconShadow ? static_cast<float>(kIconShadowPadding + std::abs(kIconShadowOffsetY)) * peak : 0;
    const float growth = (peak - 1) * icon;
    // Badges are inset into the icon. Only the lens and its shadow can cross the bar boundary.
    return {cross, icon, icon + 12, std::ceil(growth * .5F + shadow), static_cast<int>(std::ceil(growth + shadow)),
            true};
  }

  bool animateRun(std::span<LensItem> run, const Metrics& size, std::optional<float> pointer, float peak, float blend) {
    bool moving = false;
    float extra = 0;
    for (auto& item : run) {
      float target = 1;
      if (pointer) {
        const float t = std::abs(*pointer - item.center) / (1.5F * size.pitch);
        if (t < 1) {
          const float weight = std::cos(t * std::numbers::pi_v<float> * .5F);
          target += (peak - 1) * weight * weight;
        }
      }
      item.zoom = std::lerp(item.zoom, target, blend);
      if (std::abs(item.zoom - target) < .001F) {
        item.zoom = target;
      } else {
        moving = true;
      }
      extra += size.icon * (item.zoom - 1);
    }
    // Share the extra width around the run's resting center. Consume inter-icon gaps before crossing a neighbor.
    float shift = -extra * .5F;
    for (auto& item : run) {
      const float half = size.icon * (item.zoom - 1) * .5F;
      shift += half;
      const float travel = std::max(0.F, size.pad + (size.pitch - size.icon) * .5F - half);
      item.shift = std::clamp(shift, -travel, travel);
      shift += half;
    }
    return moving;
  }

  Viewport viewport(float natural, float available, float pitch) {
    if (natural <= available) {
      return {natural, 0, false, 0};
    }
    const float button = std::clamp(pitch * .5F, 16.F, 28.F);
    if (available < 2 * button + pitch) {
      return {std::max(0.F, std::min(available, pitch)), 0, true, 0};
    }
    const float width = available - 2 * button;
    return {width, button, false, natural - width};
  }
} // namespace shell::dock
