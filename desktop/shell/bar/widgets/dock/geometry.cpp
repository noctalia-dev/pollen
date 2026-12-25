#include "shell/bar/widgets/dock/geometry.h"

#include "shell/bar/widgets/dock/icon_shadow.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace shell::dock {
  Metrics
  metrics(const DockWidgetOptions& options, float thickness, float scale, float backgroundFraction, float border) {
    using pollen::desktop::ipc::dock::Appearance;
    const float nest = options.grouped() ? std::max(1.F, std::round(2 * scale)) : 0.F;
    const float cross = std::max(1.F, std::round(thickness * backgroundFraction) - 2 * (border * scale + nest));
    const bool magnified =
        options.appearance == Appearance::Magnified || (options.appearance == Appearance::Auto && cross >= 48.F);
    if (!magnified) {
      // Leave groups room for the activity marks inside their border.
      const float limit = options.grouped() ? std::round(cross * .65F) : cross - 4;
      const float icon = std::max(1.F, std::min(std::round(Style::baseGlyphSize * scale), limit));
      return {cross, icon, icon + 2 * std::round(Style::spaceXs * scale), 0, 0, false};
    }
    const float icon = std::max(1.F, std::min({std::round(.75F * cross), std::round(48 * scale), 128.F}));
    const float peak = options.magnificationScale;
    const float shadow =
        options.iconShadow ? static_cast<float>(kIconShadowPadding + std::abs(kIconShadowOffsetY)) * peak : 0;
    const float growth = (peak - 1) * icon;
    const float pitch = icon + 12;
    // Just enough for an end icon to reach its peak over its own slot.
    const float pad = std::max(0.F, std::ceil((icon + growth - pitch) * .5F));
    // Badges are inset into the icon. Only the lens and its shadow can cross the bar boundary.
    return {cross, icon, pitch, pad, static_cast<int>(std::ceil(growth + shadow)), true};
  }

  Mark mark(const Metrics& size, bool grouped) {
    const float space = std::floor((size.cross - size.icon) * .5F);
    const float edge = grouped ? kActiveGroupBorder + 1 : 0;
    const float room = space - edge;
    const float thickness = std::clamp(room, 1.F, 3.F);
    const float inset = edge + std::max(0.F, std::floor((room - thickness) * .5F));
    return {thickness, std::max(0.F, std::min(inset, space - thickness))};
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
    if (run.empty()) {
      return moving;
    }
    // Share the extra width around the run's resting center, keeping every icon within pad of the run's ends.
    const float reach = size.pitch * .5F + size.pad;
    const float low = run.front().center - reach;
    const float high = run.back().center + reach;
    float shift = -extra * .5F;
    for (auto& item : run) {
      const float half = size.icon * (item.zoom - 1) * .5F;
      const float extent = size.icon * item.zoom * .5F;
      shift += half;
      item.shift = std::max(low + extent, std::min(high - extent, item.center + shift)) - item.center;
      shift += half;
    }
    return moving;
  }

  SpanState interpolateSpan(std::optional<SpanState> from, SpanState target, float progress) {
    if (progress >= 1.F) {
      return target;
    }
    if (!from) {
      // Let neighbors make room before painting the incoming tile.
      return {target.start, target.length, std::max(0.F, 2.F * progress - 1.F)};
    }
    return {
        std::lerp(from->start, target.start, progress), std::lerp(from->length, target.length, progress),
        std::lerp(from->opacity, target.opacity, progress)
    };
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
