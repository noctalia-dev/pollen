#include "preview.h"

#include "catalog.h"
#include "ui_parts.h"

#include <algorithm>

namespace pollen {
  namespace {
    using namespace parts;
    int number(const Model& m, std::string_view id) { return std::get<int>(m.get(id)); }

    void rect(Node& p, Color c, float x, float y, float w, float h, float radius = 4) {
      place(p, box(c, w, h, radius), x, y);
    }
    void windows(Box& scene, const Model& model, std::string_view layout, float x, float y, float w, float h) {
      const auto gap = std::min(h * .12F, 2.F + number(model, "layout.gap") * .24F);
      const auto radius = std::clamp(number(model, "appearance.corner_radius") * .42F, 0.F, 9.F);
      auto tile = [&](float left, float top, float width, float height, bool focused = false) {
        const auto r = std::min({radius, width * .23F, height * .23F});
        const bool light = isResolvedLightTheme();
        const auto selected = lerpColor(palette.surface, palette.primary, light ? .27F : .46F);
        const auto normal = palette.surfaceContainerHigh;
        if (layout == "Stacking") {
          rect(scene, withAlpha(palette.shadow, .23F), x + left, y + top + 2, width, height, r);
        }
        auto block = box(focused ? selected : normal, width, height, r);
        block->setBorder(focused ? palette.primary : withAlpha(palette.outlineVariant, .8F), 1);
        place(scene, std::move(block), x + left, y + top);
      };
      if (layout == "Stacking") {
        const float tw = w * .64F, th = h * .65F;
        tile(w - tw, 0, tw, th);
        tile(0, h - th, tw, th);
        tile((w - tw) * .5F, (h - th) * .5F, tw, th, true);
      } else if (layout == "Dwindle") {
        const float half = (w - gap) * .5F, row = (h - gap) * .5F, small = (half - gap) * .5F;
        tile(0, 0, half, h);
        tile(half + gap, 0, half, row);
        tile(half + gap, row + gap, small, row);
        tile(w - small, row + gap, small, row, true);
      } else if (layout == "Master") {
        const auto position = selected(model, "layout.master.position");
        const bool center = position == "Center";
        const auto available = w - gap * (center ? 2 : 1);
        const float primary = available * number(model, "layout.master.default_width_fraction") / 100.F;
        const float stack = (available - primary) / (center ? 2.F : 1.F);
        tile(position == "Left" ? 0 : stack + gap, 0, primary, h, true);
        const float side = position == "Left" ? primary + gap : 0;
        const float row = (h - gap) * .5F;
        tile(side, 0, stack, row);
        tile(side, row + gap, stack, row);
        if (center) {
          tile(w - stack, 0, stack, row);
          tile(w - stack, row + gap, stack, row);
        }
      } else {
        const auto col = w * .4F;
        tile(0, 0, col, h);
        tile(col + gap, 0, col, h, true);
        tile(2 * (col + gap), 0, col, h);
      }
    }
  } // namespace

  std::unique_ptr<Box> layoutPreview(const Model& model, std::string_view mode, float w, float h) {
    auto diagram = box(isResolvedLightTheme() ? rgbHex(0xf5f2ee) : rgbHex(0x181818), w, h, 7);
    diagram->setBorder(withAlpha(palette.outlineVariant, .55F), 1);
    diagram->setClipChildren(true);
    windows(*diagram, model, mode, 7, 7, w - 14, h - 14);
    return diagram;
  }
} // namespace pollen
