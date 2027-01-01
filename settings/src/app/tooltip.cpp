#include "app/tooltip.h"

#include "render/scene/input_area.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <chrono>

namespace pollen {
  using namespace parts;

  Tooltip::Tooltip(std::function<void()> requestLayout) : m_requestLayout(std::move(requestLayout)) {}

  void Tooltip::schedule(const InputArea* area) {
    m_timer.stop();
    m_ready = false;
    if (m_node) {
      m_requestLayout();
    }
    if (area && area->hasTooltip()) {
      // The control may be rebuilt before the timer fires. sync() receives the one that is current then.
      m_timer.start(std::chrono::milliseconds(500), [this] {
        m_ready = true;
        m_requestLayout();
      });
    }
  }

  void Tooltip::sync(Node& root, Renderer& renderer, const InputArea* area) {
    if (!m_ready || !area) {
      if (m_node) {
        root.removeChild(m_node);
        m_node = nullptr;
      }
      return;
    }
    const float gap = Style::spaceSm;
    const float width = root.width(), height = root.height();
    if (!m_node) {
      const auto hint = area->tooltipContent();
      const auto* message = std::get_if<std::string>(&hint);
      if (!message || message->empty()) {
        return;
      }
      auto tip = card(gap);
      tip->setHitTestVisible(false);
      tip->setZIndex(102);
      tip->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      tip->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
      auto label = parts::text(*message, Style::fontSizeCaption, ColorRole::OnSurface, FontWeight::Normal, 0);
      label->setMaxWidth(std::min(width - 4 * gap, Style::fontSizeCaption * 44));
      tip->addChild(std::move(label));
      tip->layout(renderer);
      m_node = place(root, std::move(tip), 0, 0);
    }
    float x, y;
    Node::mapToScene(area, 0, 0, x, y);
    Node::mapFromScene(&root, x, y, x, y);
    const float below = y + area->height() + gap;
    x += (area->width() - m_node->width()) / 2;
    y = below + m_node->height() + gap <= height ? below : y - m_node->height() - gap;
    m_node->setPosition(std::clamp(x, gap, std::max(gap, width - gap - m_node->width())), std::max(gap, y));
  }
} // namespace pollen
