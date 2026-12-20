#pragma once

#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/node.h"
#include "shell/panel/panel.h"
#include "ui/builders.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace panel_resize {

  inline LayoutSize measure(Panel& panel, Renderer& renderer, float maxWidth, float maxHeight) {
    const auto size = panel.fittedCardSize();
    const float w = size ? std::clamp(size->width, 1.0F, maxWidth) : maxWidth;
    float h = size ? std::clamp(size->height, 1.0F, maxHeight) : maxHeight;
    if (panel.fitsContentHeight()) {
      // Measure at the destination width so wrapping and scrollbar gutters match the final view.
      const float padding = panel.hasDecoration() ? panel.contentScale() * Style::panelPadding : 0.0F;
      const float width = std::max(0.0F, w - 2 * padding);
      panel.layout(renderer, width, std::max(0.0F, h - 2 * padding));
      const float measured = panel.measureContentHeight(renderer, width) + 2 * padding;
      h = std::clamp(measured, 1.0F, h);
    }
    return {w, h};
  }

  // A data refresh can recycle the old rows before we know the new height.
  inline std::unique_ptr<Node>
  beforeUpdate(RenderContext& context, const RenderTarget& target, const Panel& panel, const Node& content) {
    if (!panel.root()
        || !content.layoutDirty()
        || !panel.fitsContentHeight()
        || panel.outgoingView()
        || !MotionService::instance().enabled()) {
      return {};
    }
    return context.snapshot(target, content);
  }

  // Reveal the new rows from the top while the card clips the old ones from below.
  // Only the live tree handles input, even when a click interrupts the collapse.
  class Collapse final : public Node {
  public:
    Collapse(Node& live, std::unique_ptr<Node> previous) : m_live(live), m_opacity(live.opacity()) {
      setHitTestVisible(false);
      setParticipatesInLayout(false);
      m_newClip = addChild(ui::node({.opacity = m_opacity, .clipChildren = true}));
      m_newClip->addChild(std::make_unique<RenderProxyNode>(&live));
      m_oldClip = addChild(ui::node({.clipChildren = true}));
      m_previous = m_oldClip->addChild(std::move(previous));
      m_live.setOpacity(0.0F);
      apply(0.0F);
    }

    void apply(float progress) {
      const float split = m_live.height() * progress;
      m_newClip->setFrameSize(m_live.width(), split);
      m_oldClip->setPosition(0, split);
      m_oldClip->setFrameSize(m_previous->width(), std::max(0.0F, m_previous->height() - split));
      m_previous->setPosition(0, -split);
      m_previous->setOpacity(std::min(1.0F, 2.0F * (1.0F - progress)));
    }

    void finish() { m_live.setOpacity(m_opacity); }

  private:
    Node& m_live;
    float m_opacity;
    Node* m_newClip;
    Node* m_oldClip;
    Node* m_previous;
  };

} // namespace panel_resize
