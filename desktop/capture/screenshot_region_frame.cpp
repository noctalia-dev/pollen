#include "capture/screenshot_region_frame.h"

#include "capture/screenshot_region_badge.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <string>

namespace {

  constexpr float kDimensionFontSize = 14.0F;
  constexpr float kDimensionPaddingX = 6.0F;
  constexpr float kDimensionPaddingY = 4.0F;

} // namespace

namespace capture {

  void RegionFrame::build(Node& parent, float dimOpacity, float borderWidth, bool withSelection) {
    m_borderWidth = borderWidth;
    // The hole itself stays fully transparent so it shows real colors and never tints the captured pixels.
    const auto makeStrip = [&] {
      return static_cast<Box*>(parent.addChild(
          ui::box({
              // Fixed black scrim so it darkens under every theme.
              .fill = fixedColorSpec(rgba(0.0F, 0.0F, 0.0F, 1.0F)),
              .width = 0.0F,
              .height = 0.0F,
              .opacity = dimOpacity,
              .configure = [](Box& box) { box.setPosition(0.0F, 0.0F); },
          })
      ));
    };
    m_top = makeStrip();
    m_bottom = makeStrip();
    m_left = makeStrip();
    m_right = makeStrip();
    if (!withSelection) {
      return;
    }

    Color border = colorForRole(ColorRole::Primary);
    border.a = 1.0F;
    m_selection = static_cast<Box*>(parent.addChild(
        ui::box({
            .visible = false,
            .configure = [border, borderWidth](Box& box) { box.setBorder(fixedColorSpec(border), borderWidth); },
        })
    ));

    Color badgeFill = colorForRole(ColorRole::Surface);
    badgeFill.a = 0.94F;
    auto badge = ui::box({
        .fill = fixedColorSpec(badgeFill),
        .styleRadius = Style::radiusSm,
        .visible = false,
        .configure = [border](Box& box) { box.setBorder(fixedColorSpec(border), 1.0F); },
    });
    m_label = static_cast<Label*>(badge->addChild(
        ui::label({
            .fontSize = kDimensionFontSize,
            .fontWeight = FontWeight::Bold,
            .color = fixedColorSpec(border),
        })
    ));
    m_badge = static_cast<Box*>(parent.addChild(std::move(badge)));
  }

  void RegionFrame::clear(float surfaceW, float surfaceH) {
    layoutStrips(surfaceW, surfaceH, 0.0F, 0.0F, 0.0F, 0.0F);
    if (m_selection != nullptr) {
      m_selection->setVisible(false);
    }
    hideBadge();
  }

  void RegionFrame::showHole(float surfaceW, float surfaceH, float x0, float y0, float x1, float y1) {
    layoutStrips(surfaceW, surfaceH, x0, y0, x1, y1);
    m_holeX0 = x0;
    m_holeY0 = y0;
    m_holeX1 = x1;
    m_holeY1 = y1;
    if (m_selection == nullptr) {
      return;
    }
    // The outline is inset, so expand it outward to keep the border out of the captured (undimmed) region.
    m_selection->setVisible(true);
    m_selection->setPosition(x0 - m_borderWidth, y0 - m_borderWidth);
    m_selection->setSize((x1 - x0) + (m_borderWidth * 2.0F), (y1 - y0) + (m_borderWidth * 2.0F));
  }

  void RegionFrame::showBadge(Renderer& renderer, std::string_view text, float surfaceW, float surfaceH) {
    if (m_badge == nullptr || m_label == nullptr) {
      return;
    }
    m_label->setText(std::string(text));
    m_label->measure(renderer);
    const float badgeWidth = m_label->width() + (kDimensionPaddingX * 2.0F);
    const float badgeHeight = m_label->height() + (kDimensionPaddingY * 2.0F);
    m_badge->setSize(badgeWidth, badgeHeight);
    const auto position = placeRegionBadge(
        surfaceW, surfaceH, m_holeX0 - m_borderWidth, m_holeY0 - m_borderWidth, m_holeX1 + m_borderWidth,
        m_holeY1 + m_borderWidth, badgeWidth, badgeHeight
    );
    m_badge->setPosition(position.x, position.y);
    m_label->setPosition(kDimensionPaddingX, kDimensionPaddingY);
    m_badge->setVisible(true);
  }

  void RegionFrame::hideBadge() {
    if (m_badge != nullptr) {
      m_badge->setVisible(false);
    }
  }

  void RegionFrame::layoutStrips(float surfaceW, float surfaceH, float x0, float y0, float x1, float y1) {
    x0 = std::clamp(x0, 0.0F, surfaceW);
    x1 = std::clamp(x1, 0.0F, surfaceW);
    y0 = std::clamp(y0, 0.0F, surfaceH);
    y1 = std::clamp(y1, 0.0F, surfaceH);
    if (x1 < x0 || y1 < y0) {
      x0 = y0 = x1 = y1 = 0.0F;
    }
    if (m_top == nullptr) {
      return;
    }
    m_top->setPosition(0.0F, 0.0F);
    m_top->setSize(surfaceW, y0);
    m_bottom->setPosition(0.0F, y1);
    m_bottom->setSize(surfaceW, surfaceH - y1);
    m_left->setPosition(0.0F, y0);
    m_left->setSize(x0, y1 - y0);
    m_right->setPosition(x1, y0);
    m_right->setSize(surfaceW - x1, y1 - y0);
  }

} // namespace capture
