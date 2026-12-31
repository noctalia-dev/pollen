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

void PanelCard::setPlacement(const panel_placement::Placement& placement) {
  const auto adopt = [](Axis& axis, int origin, int extent, Axis::Align align, std::optional<float> anchor,
                        panel_placement::Snap snap) {
    axis.origin = origin;
    axis.extent = extent;
    axis.align = align;
    axis.anchor = anchor;
    axis.snap = snap;
  };
  adopt(m_x, placement.rect.x, placement.rect.width, placement.alignX, placement.clickX, placement.snapX);
  adopt(m_y, placement.rect.y, placement.rect.height, placement.alignY, placement.clickY, placement.snapY);
}

void PanelCard::mount(Panel& panel, Node& root, Node& content) {
  m_panel = &panel;
  m_root = &root;
  m_content = &content;
}

InputRect PanelCard::outputRect() const {
  auto rect = InputRect::fromLayout(shownRect());
  rect.x += m_x.origin;
  rect.y += m_y.origin;
  return rect;
}

LayoutRect PanelCard::shownRect() const {
  return {
      std::lerp(m_morphFrom.x, m_rect.x, m_morph), std::lerp(m_morphFrom.y, m_rect.y, m_morph),
      std::lerp(m_morphFrom.width, m_rect.width, m_morph), std::lerp(m_morphFrom.height, m_rect.height, m_morph)
  };
}

PanelCard::Previous PanelCard::handOver(LayoutRect shown, std::unique_ptr<Node> content) const {
  Previous previous{.card = shown, .content = std::move(content)};
  Node::absolutePosition(m_content, previous.contentX, previous.contentY);
  const auto x = static_cast<float>(m_x.origin), y = static_cast<float>(m_y.origin);
  previous.card.x += x;
  previous.card.y += y;
  previous.contentX += x;
  previous.contentY += y;
  return previous;
}

void PanelCard::morphFrom(Previous previous) {
  if (m_animation && !m_panel->viewTransition()) {
    m_animations.cancel(std::exchange(m_animation, 0));
    m_x.size = {m_x.target};
    m_y.size = {m_y.target};
    finishCollapse();
    resize(m_x.target, m_y.target);
  }
  const auto x = static_cast<float>(m_x.origin), y = static_cast<float>(m_y.origin);
  m_morphFrom = previous.card;
  m_morphFrom.x -= x;
  m_morphFrom.y -= y;
  Node* old = nullptr;
  if (previous.content) {
    old = m_content->parent()->addChild(std::move(previous.content));
    old->setPosition(previous.contentX - x, previous.contentY - y);
  }
  const auto apply = [this, old](float t) {
    m_morph = t;
    // One after the other, so text never shows through text.
    constexpr float kOldGone = 0.3F;
    m_content->setOpacity(std::max(0.0F, (t - kOldGone) / (1.0F - kOldGone)));
    if (old) {
      old->setOpacity(std::max(0.0F, 1.0F - t / kOldGone));
    }
    m_onMoved();
  };
  apply(0.0F);
  m_animations.animateSpring(
      {0}, 1.0F, kLayoutSpring, apply,
      [this, old] {
        if (old) {
          m_content->parent()->removeChild(old);
        }
      },
      m_root
  );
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
  // Scrollbars and the media visualizer sit in the padding.
  m_content->setClipChildren(m_options.fitContent, kPadding, kPadding);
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
      m_animations.cancel(std::exchange(m_animation, 0));
      finishCollapse();
      if (views || !animate || m_morph < 0.5F) {
        m_x.size = {w};
        m_y.size = {h};
      }
      if (views) {
        m_animation = panel_resize::animateViewChange(
            m_animations, *views,
            [this, fromW, fromH](float t) { resize(std::lerp(fromW, m_x.target, t), std::lerp(fromH, m_y.target, t)); },
            [this, views] {
              if (views->phase == Panel::ViewTransition::Phase::Finished) {
                m_animation = 0;
              }
              m_onContentChanged();
            }
        );
      } else if (animate && m_morph < 0.5F) {
        // Content that arrives early redirects the morph from where it is. A second animation would pull against it.
        const auto shown = shownRect();
        m_rect = bounds(w, h);
        const auto rebase = [t = m_morph](float now, float to) { return (now - to * t) / (1.0F - t); };
        m_morphFrom = {
            rebase(shown.x, m_rect.x), rebase(shown.y, m_rect.y), rebase(shown.width, m_rect.width),
            rebase(shown.height, m_rect.height)
        };
        resize(w, h);
      } else if (animate) {
        if (previous && w == fromW && h < fromH) {
          m_collapse = panel_resize::Collapse::attach(*m_content, *m_panel->root(), std::move(previous));
        }
        m_x.size.value = fromW;
        m_y.size.value = fromH;
        m_animation = m_animations.animateSprings(
            {kLayoutSpring.stiffness, 0.05},
            [this, fromH](const SpringStep& step) {
              const bool widthDone = step.advance(m_x.size, m_x.target);
              const bool heightDone = step.advance(m_y.size, m_y.target);
              resize(static_cast<float>(m_x.size.value), static_cast<float>(m_y.size.value));
              if (m_collapse) {
                m_collapse->apply(std::clamp((fromH - m_rect.height) / (fromH - m_y.target), 0.0F, 1.0F));
              }
              return widthDone && heightDone;
            },
            [this] {
              m_animation = 0;
              finishCollapse();
            },
            m_root
        );
      } else {
        resize(w, h);
      }
    }
  }
}
