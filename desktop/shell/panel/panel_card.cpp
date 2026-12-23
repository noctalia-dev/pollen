#include "shell/panel/panel_card.h"

#include "shell/panel/panel.h"
#include "shell/panel/panel_resize.h"
#include "ui/style.h"

#include <cmath>
#include <utility>

PanelCard::PanelCard(
    AnimationManager& animations, std::function<void()> onMoved, std::function<void()> onContentChanged
)
    : m_animations(animations), m_onMoved(std::move(onMoved)), m_onContentChanged(std::move(onContentChanged)) {}

void PanelCard::open(const Options& options) {
  reset();
  m_options = options;
}

void PanelCard::setPlacement(const panel_placement::Placement& placement) {
  const auto adopt = [](Axis& axis, int origin, int extent, Axis::Align align, std::optional<float> anchor) {
    axis.origin = origin;
    axis.extent = extent;
    axis.align = align;
    axis.anchor = anchor;
  };
  adopt(m_x, placement.rect.x, placement.rect.width, placement.alignX, placement.clickX);
  adopt(m_y, placement.rect.y, placement.rect.height, placement.alignY, placement.clickY);
}

void PanelCard::mount(Panel& panel, Node& root, Node& content) {
  m_panel = &panel;
  m_root = &root;
  m_content = &content;
}

void PanelCard::reset() {
  m_options = {};
  m_x = {};
  m_y = {};
  m_rect = {};
  m_contentWidth = 0.0F;
  m_contentHeight = 0.0F;
  m_panel = nullptr;
  m_root = nullptr;
  m_content = nullptr;
  m_animation = 0;
  m_collapse = nullptr;
}

InputRect PanelCard::outputRect() const {
  auto rect = InputRect::fromLayout(m_rect);
  rect.x += m_x.origin;
  rect.y += m_y.origin;
  return rect;
}

void PanelCard::resize(float width, float height) {
  m_rect = bounds(width, height);
  m_onMoved();
  placeContent();
}

void PanelCard::fitSurface(int width, int height) {
  const auto fitAxis = [this](Axis& axis, int available, bool fill, float& size) {
    const int room = std::max(1, available);
    if (m_options.fitContent) {
      axis.extent = std::min(axis.extent, room);
    }
    size = fill ? static_cast<float>(room) : std::min(size, static_cast<float>(room));
  };
  fitAxis(m_x, width, m_options.fillWidth, m_rect.width);
  fitAxis(m_y, height, m_options.fillHeight, m_rect.height);
}

void PanelCard::placeContent() {
  if (m_content == nullptr) {
    return;
  }
  const float w = m_root->width();
  const float h = m_root->height();
  const auto panelX = m_rect.x;
  const auto panelY = m_rect.y;
  const float panelW = m_rect.width > 0 ? m_rect.width : w;
  const float panelH = m_rect.height > 0 ? m_rect.height : h;
  const float kPadding = m_panel->hasDecoration() ? m_panel->contentScale() * Style::panelPadding : 0.0F;
  // Lay out at the destination size once. Only the clip and decoration move during the transition.
  const auto inner = [kPadding](float size) { return std::max(0.0F, size - 2 * kPadding); };
  const float innerW = inner(panelW);
  const float innerH = inner(panelH);
  const bool hasTarget = m_x.target > 0.0F;
  m_contentWidth = hasTarget ? inner(m_x.target) : innerW;
  m_contentHeight = hasTarget ? inner(m_y.target) : innerH;
  m_content->setClipChildren(m_options.fitContent);
  m_content->setPosition(panelX + kPadding, panelY + kPadding);
  m_content->setFrameSize(innerW, innerH);
  if (hasTarget && m_panel->root()) {
    const auto target = bounds(m_x.target, m_y.target);
    m_panel->root()->setPosition(target.x - panelX, m_panel->viewTransition() ? target.y - panelY : 0.0F);
  }
}

void PanelCard::finishCollapse() {
  if (auto* collapse = std::exchange(m_collapse, nullptr)) {
    collapse->finish();
    m_content->removeChild(collapse);
  }
}

void PanelCard::layout(Renderer& renderer, bool contentUpdated, std::unique_ptr<Node> previous) {
  if (m_options.fitContent) {
    fitContent(renderer, contentUpdated, std::move(previous));
  }
  m_panel->layout(renderer, m_contentWidth, m_contentHeight);
}

void PanelCard::fitContent(Renderer& renderer, bool contentUpdated, std::unique_ptr<Node> previous) {
  const auto [w, h] =
      panel_resize::measure(*m_panel, renderer, static_cast<float>(m_x.extent), static_cast<float>(m_y.extent));
  auto* views = m_panel->viewTransition();
  const bool switching = views && views->phase == Panel::ViewTransition::Phase::Pending;
  if (m_x.target != w || m_y.target != h || switching) {
    const float fromW = m_rect.width;
    const float fromH = m_rect.height;
    if (views) {
      views->preservePosition(bounds(m_x.target, m_y.target), bounds(w, h));
    }
    // Layout-only frames follow controls that already animate their own height.
    const bool animate = m_y.target != 0 && (w != fromW || (h != fromH && contentUpdated));
    m_x.target = w;
    m_y.target = h;
    placeContent();
    if (!views || switching) {
      m_animations.cancel(m_animation);
      finishCollapse();
      const auto applySize = [this, fromW, fromH](float t) {
        resize(std::lerp(fromW, m_x.target, t), std::lerp(fromH, m_y.target, t));
        if (m_collapse) {
          m_collapse->apply(t);
        }
      };
      if (views) {
        m_animation = panel_resize::animateViewChange(m_animations, *views, applySize, m_onContentChanged);
      } else if (animate) {
        if (previous && w == fromW && h < fromH) {
          m_collapse = panel_resize::Collapse::attach(*m_content, *m_panel->root(), std::move(previous));
        }
        m_animation = m_animations.animate(
            0, 1, Style::animNormal + Style::animFast, Easing::EaseInOutQuad, applySize, [this] { finishCollapse(); },
            m_root
        );
      } else {
        resize(w, h);
      }
    }
  }
}
