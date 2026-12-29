#include "shell/bar/widgets/dock/geometry.h"

#include "config/config_types.h"
#include "shell/bar/widgets/dock/icon_shadow.h"
#include "ui/style.h"
#include "wayland/surface.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace shell::dock {
  InputRect visibleIconBounds(const Node& icon) {
    float left, top, right, bottom;
    Node::transformedBounds(&icon, left, top, right, bottom);
    for (const Node* node = &icon; node; node = node->parent()) {
      if (!node->visible() || node->opacity() <= 0.F) {
        return {};
      }
      if (node->clipChildren() || !node->parent()) {
        float x, y, x2, y2;
        Node::transformedBounds(node, x, y, x2, y2);
        left = std::max(left, x - node->clipOutsetH());
        top = std::max(top, y - node->clipOutsetV());
        right = std::min(right, x2 + node->clipOutsetH());
        bottom = std::min(bottom, y2 + node->clipOutsetV());
      }
    }
    if (right <= left || bottom <= top) {
      return {};
    }
    return InputRect::fromLayout({left, top, right - left, bottom - top});
  }

  Metrics metrics(
      const DockWidgetOptions& options, float thickness, float scale, float backgroundFraction,
      const WidgetBackgroundSpec& background
  ) {
    using pollen::desktop::ipc::dock::Appearance;
    float nest = options.grouped() ? std::max(1.F, std::round(2 * scale)) : 0.F;
    const float border = background.enabled && background.border ? background.borderWidth : 0.F;
    const auto usable = [&](float fraction) {
      return std::max(1.F, std::round(thickness * fraction) - 2 * (border * scale + nest));
    };
    // Decide Auto before applying the compact margin or the default bottom dock loses its lens.
    float cross = usable(background.enabled ? backgroundFraction : 1.F);
    const bool magnified =
        options.appearance == Appearance::Magnified || (options.appearance == Appearance::Auto && cross >= 48.F);
    if (!magnified) {
      const float glyph = std::round(Style::baseGlyphSize * scale);
      // A growing inset would shrink the icons as the scale goes up.
      nest = std::min(nest, 2.F);
      cross = usable(backgroundFraction);
      if (!background.enabled) {
        // Without paint to stay inside, scaled icons may use up the margin.
        const float wanted =
            options.grouped() ? std::max(std::ceil(glyph / .65F), glyph + 2 * (kActiveGroupBorder + 1)) : glyph + 4;
        cross = std::max(cross, std::min(wanted, usable(1)));
      }
      // Leave groups room for the activity marks inside their border.
      const float limit =
          options.grouped() ? std::min(std::round(cross * .65F), cross - 2 * (kActiveGroupBorder + 1)) : cross - 4;
      const float icon = std::max(1.F, std::min(glyph, limit));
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

  HeaderLayout headerLayout(
      pollen::desktop::ipc::dock::WorkspaceLabelPlacement placement, bool badge, float mainSize, float crossSize,
      float cross, float gap
  ) {
    using pollen::desktop::ipc::dock::WorkspaceLabelPlacement;
    if (mainSize == 0) {
      return {};
    }
    const float middle = std::floor((cross - crossSize) * .5F);
    if (placement == WorkspaceLabelPlacement::Inside) {
      const float length = std::max(mainSize + cross * .4F, cross * .7F);
      return {0, std::floor((length - mainSize) * .5F), middle, length};
    }
    const bool corner = placement == WorkspaceLabelPlacement::Corner;
    // Only an opaque badge can straddle the outline without a stroke through the text.
    const float overhang = badge ? std::round(mainSize * (corner ? .2F : .4F)) : mainSize + gap;
    return {overhang, 0, corner ? 0 : middle, mainSize + gap};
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

  Vec2 PreviewGrid::position(std::size_t index) const {
    const float pitchX = cardWidth + Style::spaceSm;
    const float pitchY = cardHeight + Style::spaceSm;
    if (flow == PreviewFlow::Rows) {
      const auto column = index % columns;
      const auto rowCount = std::min(columns, count - (index - column));
      const float inset = static_cast<float>(columns - rowCount) * .5F;
      return {std::round((inset + static_cast<float>(column)) * pitchX), static_cast<float>(index / columns) * pitchY};
    }

    // Fill the tallest columns nearest the bar. Center each shorter column vertically.
    const auto rows = 1 + (count - 1) / columns;
    const auto fullColumns = 1 + (count - 1) % columns;
    const auto fullCount = fullColumns * rows;
    const bool shorter = index >= fullCount;
    const auto offset = shorter ? index - fullCount : index;
    const auto length = shorter ? rows - 1 : rows;
    auto column = (shorter ? fullColumns : 0) + offset / length;
    if (flow == PreviewFlow::ColumnsFromRight) {
      column = columns - 1 - column;
    }
    const float row = static_cast<float>(offset % length) + (shorter ? .5F : 0.F);
    return {static_cast<float>(column) * pitchX, std::round(row * pitchY)};
  }

  PreviewGrid previewGrid(
      std::size_t count, float width, float height, float aspect, pollen::desktop::ipc::dock::PreviewSize size,
      PreviewFlow flow
  ) {
    using pollen::desktop::ipc::dock::PreviewSize;
    constexpr float gap = Style::spaceSm;
    if (count == 0 || width < 160.F || height < 96.F) {
      return {};
    }
    const float imageHeight = size == PreviewSize::Small ? 100.F : size == PreviewSize::Large ? 180.F : 136.F;
    const float cardHeight = std::min(height - 2 * gap, imageHeight + PreviewGrid::headerHeight + gap);
    const float target = std::max(152.F, std::round(imageHeight * std::clamp(aspect, 1.15F, 1.8F)) + 2 * gap);
    // Prefer four previews along the bar. Use more space when it saves scrolling.
    constexpr std::size_t preferred = 4;
    const auto fit = [](float extent, float cell) {
      return std::max<std::size_t>(1, static_cast<std::size_t>((extent - gap) / (cell + gap)));
    };
    const auto divideUp = [count](std::size_t slots) { return 1 + (count - 1) / slots; };
    const auto maxColumns = fit(width, target);
    const auto maxRows = fit(height, cardHeight);
    std::size_t columns;
    std::size_t rows;
    if (flow == PreviewFlow::Rows) {
      rows = divideUp(std::min(maxColumns, std::max(preferred, divideUp(maxRows))));
      columns = divideUp(rows);
    } else {
      columns = std::min(maxColumns, divideUp(std::min(preferred, maxRows)));
      rows = divideUp(columns);
    }
    const float contentHeight = static_cast<float>(rows) * (cardHeight + gap) - gap;
    const float gutter = contentHeight + 2 * gap > height ? Style::scrollbarWidth + Style::scrollbarGap : 0.F;
    const float cardWidth = std::min(target, std::floor((width - gap - gutter) / static_cast<float>(columns)) - gap);
    return {
        flow,
        count,
        columns,
        cardWidth,
        cardHeight,
        contentHeight,
        gap + static_cast<float>(columns) * (cardWidth + gap) + gutter,
        std::min(height, contentHeight + 2 * gap)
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
