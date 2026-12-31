#pragma once

#include "render/animation/animation_manager.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/node.h"
#include "shell/panel/panel.h"
#include "ui/builders.h"
#include "ui/style.h"

#include <algorithm>
#include <functional>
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
  beforeUpdate(RenderContext& context, const RenderTarget& target, Panel& panel, const Node& content) {
    if (!panel.root()
        || !content.layoutDirty()
        || !panel.fitsContentHeight()
        || panel.viewTransition()
        || !MotionService::instance().enabled()) {
      return {};
    }
    return context.snapshot(target, content);
  }

  inline AnimationManager::Id animateViewChange(
      AnimationManager& animations, Panel::ViewTransition& views, std::function<void(float)> resize,
      const std::function<void()>& refresh
  ) {
    // Let the old text disappear in place. Start revealing the new view as soon as the card moves.
    constexpr double reveal = Style::animNormal / 1000.0;
    const float opacity = views.outgoing.opacity();
    const double fade = Style::animFast * opacity / 1000.0;
    views.phase = Panel::ViewTransition::Phase::Running;
    return animations.animateSprings(
        kLayoutSpring,
        [&views, opacity, fade, resize = std::move(resize), refresh, elapsed = 0.0,
         progress = SpringState{}](const SpringStep& step) mutable {
          const bool fading = elapsed < fade;
          elapsed += step.seconds();
          if (!step.snapping() && elapsed < fade) {
            views.outgoing.setOpacity(
                opacity * (1.0F - applyEasing(Easing::EaseInQuad, static_cast<float>(elapsed / fade)))
            );
            return false;
          }
          views.outgoing.setOpacity(0.0F);
          const double time = step.snapping() ? reveal : elapsed - fade;
          // On the crossing frame only the time after fade-out belongs to the spring.
          const bool settled = fading && !step.snapping() ? SpringStep(kLayoutSpring, time).advance(progress, 1)
                                                          : step.advance(progress, 1);
          resize(static_cast<float>(progress.value));
          views.incoming.setOpacity(applyEasing(Easing::EaseOutQuad, static_cast<float>(std::min(time / reveal, 1.0))));
          // A second click during fade-out must not activate a control hidden under the old view.
          if (time > 0 && !views.incoming.hitTestVisible()) {
            views.incoming.setHitTestVisible(true);
            views.incoming.setExcludeSubtreeFromTabOrder(false);
            refresh();
          }
          return settled && time >= reveal;
        },
        [&views, refresh] {
          views.phase = Panel::ViewTransition::Phase::Finished;
          refresh();
        },
        &views.outgoing
    );
  }

  // Reveal the new rows from the top while the card clips the old ones from below.
  // Only the live tree handles input, even when a click interrupts the collapse.
  class Collapse final : public Node {
  public:
    static Collapse* attach(Node& parent, Node& live, std::unique_ptr<Node> previous) {
      return static_cast<Collapse*>(
          parent.addChild(std::make_unique<Collapse>(live, std::move(previous), parent.clipOutsetH()))
      );
    }

    Collapse(Node& live, std::unique_ptr<Node> previous, float clipOutsetH) : m_live(live), m_opacity(live.opacity()) {
      setHitTestVisible(false);
      setParticipatesInLayout(false);
      m_newClip = addChild(ui::node({.opacity = m_opacity}));
      m_newClip->setClipChildren(true, clipOutsetH);
      m_newClip->addChild(std::make_unique<RenderProxyNode>(&live));
      m_oldClip = addChild(ui::node({}));
      m_oldClip->setClipChildren(true, clipOutsetH);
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
