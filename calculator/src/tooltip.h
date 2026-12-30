#pragma once

#include "core/timer_manager.h"
#include "ui/builders.h"

#include <algorithm>
#include <chrono>

namespace calc {
  class Tooltip {
  public:
    void build(Box& root) {
      auto tip = ui::row(
          {.out = &m_tip,
           .padding = Style::spaceSm,
           .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
           .styleRadius = Style::radiusMd,
           .border = colorSpecFromRole(ColorRole::OutlineVariant),
           .visible = false},
          ui::label({.out = &m_label, .font = {.size = Style::fontSizeCaption}, .maxLines = 0})
      );
      tip->setHitTestVisible(false);
      tip->setZIndex(1);
      root.addChild(std::move(tip));
    }

    void hide() {
      m_delay.stop();
      if (m_tip) {
        m_tip->setVisible(false);
      }
    }

    void sync(Renderer& renderer, const InputArea* area) {
      if (!area || !area->hasTooltip()) {
        hide();
        return;
      }
      const auto hint = area->tooltipContent();
      const auto* text = std::get_if<std::string>(&hint);
      if (!text || text->empty()) {
        hide();
        return;
      }
      if (!m_tip->visible()) {
        if (!m_delay.active()) {
          m_delay.start(std::chrono::milliseconds(500), [this] { m_tip->setVisible(true); });
        }
        return;
      }
      const float gap = Style::spaceSm;
      const auto* root = m_tip->parent();
      m_label->setText(*text);
      m_label->setMaxWidth(root->width() - 4 * gap);
      m_tip->layout(renderer);
      float x, y;
      Node::mapToScene(area, 0, 0, x, y);
      x += (area->width() - m_tip->width()) / 2;
      const float below = y + area->height() + gap;
      y = below + m_tip->height() + gap <= root->height() ? below : y - m_tip->height() - gap;
      m_tip->setPosition(std::clamp(x, gap, std::max(gap, root->width() - gap - m_tip->width())), std::max(gap, y));
    }

  private:
    Timer m_delay;
    Flex* m_tip = nullptr;
    Label* m_label = nullptr;
  };
} // namespace calc
