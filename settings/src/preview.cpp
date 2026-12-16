#include "preview.h"

#include "catalog.h"
#include "ui_parts.h"

#include <algorithm>
#include <cmath>

namespace pollen {
  namespace {
    using namespace parts;
    std::string choice(const Model& m, std::string_view id) { return std::get<std::string>(m.get(id)); }
    bool on(const Model& m, std::string_view id) { return std::get<bool>(m.get(id)); }
    int number(const Model& m, std::string_view id) { return std::get<int>(m.get(id)); }

    void rect(Node& p, Color c, float x, float y, float w, float h, float radius = 4) {
      place(p, box(c, w, h, radius), x, y);
    }
    void window(Node& p, float x, float y, float w, float h, bool active, bool titlebar, float radius) {
      if (w < 12 || h < 12) {
        return;
      }
      auto panel = box(palette.surface, w, h, radius);
      panel->setBorder(active ? palette.primary : palette.outlineVariant, active ? 1.5F : 1.0F);
      if (titlebar) {
        rect(*panel, palette.surfaceContainer, 4, 4, w - 8, 12, 3);
        rect(*panel, active ? palette.primary : palette.onSurfaceVariant, w - 15, 8, 5, 5, 2.5);
      }
      const float top = titlebar ? 23.0F : 9.0F;
      if (h > top + 15) {
        rect(*panel, palette.surfaceContainerHigh, 9, top, std::max(3.F, w * 0.55F - 12), 5, 2);
        rect(*panel, palette.surfaceContainer, 9, top + 10, std::max(3.F, w - 18), 4, 2);
        if (h > top + 30) {
          rect(*panel, palette.surfaceContainer, 9, top + 19, std::max(3.F, w * .72F - 12), 4, 2);
        }
      }
      place(p, std::move(panel), x, y);
    }
  } // namespace

  std::unique_ptr<Box> desktopPreview(const Model& model, std::string_view kind, float w, float h) {
    using namespace parts;
    const auto wallpaper = choice(model, "wallpaper.default.path");
    Color ground = rgbHex(0x342719);
    Color ridge = rgbHex(0x69462A);
    Color highlight = rgbHex(0x9A6633);
    if (wallpaper == "Verdant hills") {
      ground = rgbHex(0x263830);
      ridge = rgbHex(0x47604E);
      highlight = rgbHex(0x809379);
    } else if (wallpaper == "Blue hour") {
      ground = rgbHex(0x273646);
      ridge = rgbHex(0x40566A);
      highlight = rgbHex(0x7390AC);
    }
    if (!on(model, "wallpaper.enabled") || wallpaper == "Solid color") {
      ground = palette.surfaceContainer;
    }
    auto scene = box(ground, w, h, 12);
    scene->setClipChildren(true);
    if (on(model, "wallpaper.enabled") && wallpaper != "Solid color") {
      // Abstract stepped terrain, rendered at any scale with no bitmap dependencies.
      rect(*scene, highlight, w * .70F, -h * .20F, h * .72F, h * .72F, h * .36F);
      auto slope = box(ridge, w * .92F, h * .72F, 24);
      slope->setRotation(-0.19F);
      place(*scene, std::move(slope), -w * .07F, h * .64F);
      auto other = box(withAlpha(highlight, .52F), w * .72F, h * .60F, 26);
      other->setRotation(0.26F);
      place(*scene, std::move(other), w * .46F, h * .72F);
    }

    if (kind == "wallpaper") {
      return scene;
    }

    const auto pos = choice(model, "bar.position");
    const float bar = std::clamp(static_cast<float>(number(model, "bar.thickness")) * .45F, 10.F, 25.F);
    const bool vertical = pos == "Left" || pos == "Right";
    const float barW = vertical ? bar : w - 12;
    const float barH = vertical ? h - 12 : bar;
    const float barX = pos == "Right" ? w - bar - 6 : 6;
    const float barY = pos == "Bottom" ? h - bar - 6 : 6;
    if (on(model, "bar.enabled")) {
      rect(
          *scene,
          withAlpha(palette.surfaceContainer, static_cast<float>(number(model, "bar.background_opacity")) / 100), barX,
          barY, barW, barH, 5
      );
      for (int i = 0; i < 4; ++i) {
        const float d = static_cast<float>(i) * 9;
        rect(
            *scene, i == 0 ? palette.primary : palette.outlineVariant, barX + 4 + (vertical ? 0 : d),
            barY + 4 + (vertical ? d : 0), 5, 5, 2
        );
      }
      if (!vertical) {
        rect(*scene, palette.onSurfaceVariant, w * .46F, barY + bar * .36F, w * .08F, 3, 2);
        rect(*scene, palette.onSurfaceVariant, w - 39, barY + bar * .36F, 24, 3, 2);
      }
    }
    if (on(model, "dock.enabled")) {
      const auto dp = choice(model, "dock.position");
      const bool dv = dp == "Left" || dp == "Right";
      const float dw = dv ? 18 : w * .42F, dh = dv ? h * .42F : 18;
      const float dx = dp == "Left" ? 7 : dp == "Right" ? w - 25 : (w - dw) * .5F;
      const float dy = dp == "Top" ? bar + 11 : dp == "Bottom" ? h - 24 : (h - dh) * .5F;
      rect(*scene, palette.surface, dx, dy, dw, dh, 5);
      for (int i = 0; i < 4; ++i) {
        const float n = static_cast<float>(i);
        rect(
            *scene, i == 0 ? palette.primary : palette.onSurfaceVariant, dx + 5 + (dv ? 0 : n * (dw - 8) / 4),
            dy + 5 + (dv ? n * (dh - 8) / 4 : 0), 8, 8, 2
        );
      }
    }
    if (kind == "panels" || kind == "dock") {
      return scene;
    }

    const float gap = 4 + static_cast<float>(number(model, "layout.gap")) * .24F;
    const float radius = std::clamp(static_cast<float>(number(model, "appearance.corner_radius")) * .45F, 0.F, 12.F);
    const float left = vertical && pos == "Left" ? bar + 14 : 14;
    const float top = pos == "Top" ? bar + 14 : 14;
    const float totalW = std::max(36.F, w - left - (vertical && pos == "Right" ? bar + 14 : 14));
    const float totalH = std::max(36.F, h - top - 30 - (pos == "Bottom" ? bar + 4 : 0));
    const auto layout = choice(model, "layout.mode");
    const bool titlebar = choice(model, "appearance.title_bar.mode") != "Off";
    if (layout == "Stacking") {
      window(*scene, left + totalW * .04F, top + 3, totalW * .77F, totalH * .82F, false, titlebar, radius);
      window(*scene, left + totalW * .25F, top + totalH * .20F, totalW * .74F, totalH * .78F, true, titlebar, radius);
    } else if (layout == "Dwindle") {
      const float half = (totalW - gap) * .5F;
      window(*scene, left, top, half, totalH, true, titlebar, radius);
      window(*scene, left + half + gap, top, half, (totalH - gap) * .5F, false, titlebar, radius);
      window(
          *scene, left + half + gap, top + (totalH + gap) * .5F, half, (totalH - gap) * .5F, false, titlebar, radius
      );
    } else if (layout == "Master") {
      const float primary = (totalW - gap) * .62F;
      window(*scene, left, top, primary, totalH, true, titlebar, radius);
      window(*scene, left + primary + gap, top, totalW - primary - gap, (totalH - gap) * .5F, false, titlebar, radius);
      window(
          *scene, left + primary + gap, top + (totalH + gap) * .5F, totalW - primary - gap, (totalH - gap) * .5F, false,
          titlebar, radius
      );
    } else {
      const float col = (totalW - gap) * .46F;
      window(*scene, left, top, col, totalH, false, titlebar, radius);
      window(*scene, left + col + gap, top, col, totalH, true, titlebar, radius);
      window(*scene, left + 2 * (col + gap), top, col, totalH, false, titlebar, radius);
    }
    return scene;
  }
} // namespace pollen
