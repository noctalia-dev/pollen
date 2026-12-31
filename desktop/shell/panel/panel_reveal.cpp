#include "shell/panel/panel_reveal.h"

#include "config/config_service.h"
#include "render/core/render_math.h"
#include "shell/panel/panel.h"
#include "shell/panel/panel_surface_style.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

Node& PanelReveal::mount(Node& root) {
  if (!attached()) {
    return root;
  }
  auto clip = ui::node({});
  clip->setClipChildren(true);
  m_clip = root.addChild(std::move(clip));
  m_content = m_clip->addChild(ui::node({}));
  return *m_content;
}

LayoutRect PanelReveal::revealed(LayoutRect card) const {
  if (!attached()) {
    return card;
  }
  const bool vertical = *m_edge == AttachedRevealDirection::Right || *m_edge == AttachedRevealDirection::Left;
  float& extent = vertical ? card.width : card.height;
  const float hidden = extent * (1.0F - m_progress);
  extent -= hidden;
  if (*m_edge == AttachedRevealDirection::Up) {
    card.y += hidden;
  } else if (*m_edge == AttachedRevealDirection::Left) {
    card.x += hidden;
  }
  return card;
}

void PanelReveal::animate(
    AnimationManager& animations, Node& owner, float target, std::function<void()> onChange,
    std::function<void()> onFinished
) {
  if (m_animation) {
    if (animations.retargetSpring(m_animation, target)) {
      return;
    }
    // A finished spring may still be waiting for its completion callback this frame.
    animations.cancel(m_animation);
  }
  m_animation = animations.animate(
      m_progress, target, Style::animNormal + Style::animFast, Easing::CriticallyDampedSpring,
      [this, onChange = std::move(onChange)](float value) {
        m_progress = std::clamp(value, 0.0F, 1.0F);
        onChange();
      },
      [this, onFinished = std::move(onFinished)] {
        m_animation = 0;
        onFinished();
      },
      &owner
  );
}

void PanelReveal::apply(const Frame& frame) const {
  if (attached()) {
    applyAttached(frame);
  } else {
    applyDetached(frame);
  }
}

void PanelReveal::applyAttached(const Frame& frame) const {
  if (!m_clip) {
    return;
  }

  const float w = frame.root.width();
  const float h = frame.root.height();
  const float panelW = frame.card.width > 0 ? frame.card.width : w;
  const float panelH = frame.card.height > 0 ? frame.card.height : h;
  const auto slide = frame.slide.value_or(BarSlide{});
  const float travelX = (*m_edge == AttachedRevealDirection::Left || *m_edge == AttachedRevealDirection::Right)
      ? panelW * (1.0F - m_progress) + slide.offset
      : 0.0F;
  const float travelY = (*m_edge == AttachedRevealDirection::Up || *m_edge == AttachedRevealDirection::Down)
      ? panelH * (1.0F - m_progress) + slide.offset
      : 0.0F;

  float contentX = 0.0F;
  float contentY = 0.0F;
  switch (*m_edge) {
  case AttachedRevealDirection::Down:
    contentY = -travelY;
    break;
  case AttachedRevealDirection::Up:
    contentY = travelY;
    break;
  case AttachedRevealDirection::Right:
    contentX = -travelX;
    break;
  case AttachedRevealDirection::Left:
    contentX = travelX;
    break;
  }

  m_clip->setPosition(frame.card.x, frame.card.y);
  m_clip->setFrameSize(panelW, panelH);

  if (m_content != nullptr) {
    // Snap travel, not the resting layout: a half-pixel origin can otherwise jump on the last frame.
    const float scale = frame.surface.effectiveBufferScale();
    m_content->setPosition(
        snapToBufferPixel(contentX, scale) - frame.card.x, snapToBufferPixel(contentY, scale) - frame.card.y
    );
    m_content->setFrameSize(w, h);
  }
  if (!frame.panel.hasDecoration()) {
    return;
  }
  const bool vertical = *m_edge == AttachedRevealDirection::Right || *m_edge == AttachedRevealDirection::Left;
  const float depth = (vertical ? panelW : panelH) * m_progress;
  const float radius = Style::scaledRadiusXl(frame.panel.contentScale());
  if (frame.settledHost && !frame.hostTaken) {
    frame.surface.setPanelMaterial(
        frame.settledHost->wlSurface(), frame.card.x, frame.card.y, panelW, panelH, radius, depth
    );
  } else if (depth > 0) {
    auto material = shell::sharedMaterial(frame.config.config().shell.material);
    // The compositor joins a body to the bar, screen frame or display edge it touches. A bar that moves on its own
    // would come apart.
    material.detached = frame.joinsBar && !frame.settledHost && !frame.slide;
    material.concave = true;
    material.edge = static_cast<int>(*m_edge);
    // From inside the bar to the panel's leading edge.
    const float extent = depth + slide.overlap;
    material.x = frame.card.x;
    material.y = frame.card.y;
    switch (*m_edge) {
    case AttachedRevealDirection::Down:
      material.y -= slide.offset + slide.overlap;
      break;
    case AttachedRevealDirection::Up:
      material.y += travelY;
      break;
    case AttachedRevealDirection::Right:
      material.x -= slide.offset + slide.overlap;
      break;
    case AttachedRevealDirection::Left:
      material.x += travelX;
      break;
    }
    material.width = vertical ? extent : panelW;
    material.height = vertical ? panelH : extent;
    material.radii = radius;
    frame.surface.setMaterial(material);
  } else {
    frame.surface.clearMaterial();
  }
}

void PanelReveal::applyDetached(const Frame& frame) const {
  // The fitted card can be off-center within its surface. Scale both layers about the card center.
  const float scale = std::lerp(0.92F, 1.0F, m_progress);
  const auto& card = frame.card;
  frame.root.setTransformOrigin(card.x + card.width * 0.5F, card.y + card.height * 0.5F);
  frame.root.setScale(scale);
  frame.root.setOpacity(m_progress);
  if (!frame.panel.hasDecoration()) {
    return;
  }
  if (m_progress == 0.0F) {
    frame.surface.clearMaterial();
    return;
  }
  const float inset = (1.0F - scale) * 0.5F;
  shell::panel_surface::setMaterial(
      frame.surface, frame.config, frame.backgroundOpacity, frame.panel.contentScale() * scale,
      {card.x + card.width * inset, card.y + card.height * inset, card.width * scale, card.height * scale}, m_progress
  );
}
