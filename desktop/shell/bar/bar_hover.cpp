#include "shell/bar/bar_hover.h"

#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/bar/bar_hit_test.h"

#include <algorithm>
#include <chrono>
#include <utility>

BarHover::BarHover(
    AnimationManager& animations, const InputDispatcher& input, const BarPointer& pointer, std::span<BarLane> lanes,
    std::function<void()> requestLayout
)
    : m_animations(animations), m_input(input), m_pointer(pointer), m_lanes(lanes),
      m_requestLayout(std::move(requestLayout)) {}

void BarHover::reset() {
  m_widgetByRoot.clear();
  m_highlighted = nullptr;
  m_peek = nullptr;
  m_peekDelayTimer.stop();
}

void BarHover::addWidget(Widget& widget) {
  if (widget.outerNode() != nullptr) {
    m_widgetByRoot[widget.outerNode()] = &widget;
  }
}

Widget* BarHover::widgetFor(const Node* node) const {
  for (; node != nullptr; node = node->parent()) {
    if (const auto it = m_widgetByRoot.find(node); it != m_widgetByRoot.end()) {
      return it->second;
    }
  }
  return nullptr;
}

void BarHover::update(InputArea* hoveredArea) {
  Widget* target = widgetFor(hoveredArea);
  updateHighlight(target);
  updatePeek(target);
  updateAccordions(hoveredArea);
}

void BarHover::collapse() {
  updateAccordions(nullptr);
  updatePeek(nullptr);
}

void BarHover::updateHighlight(Widget* target) {
  if (target != nullptr && (target->barHoverBox() == nullptr || !target->wantsBarHoverTint())) {
    target = nullptr;
  }
  if (target == m_highlighted) {
    return;
  }
  if (m_highlighted != nullptr) {
    auto* previous = m_highlighted;
    previous->animateHover(previous->barHoverBox(), false);
  }
  m_highlighted = target;
  if (target != nullptr) {
    target->animateHover(target->barHoverBox(), true);
  }
}

void BarHover::animateAccordion(BarCapsuleRun& run, bool expanded) {
  run.accordionExpanded = expanded;
  m_animations.cancelForOwner(run.shell);
  m_animations.animate(
      run.accordionProgress, expanded ? 1.0F : 0.0F, run.accordionDurationMs, Easing::EaseOutCubic,
      [this, &run](float progress) {
        run.accordionProgress = progress;
        m_requestLayout();
      },
      {}, run.shell
  );
}

// An accordion run wants to be expanded while one of its widgets is hovered or, once it has started
// unfolding, while the pointer stays anywhere over its capsule (gaps and padding included).
bool BarHover::wantsExpansion(const BarCapsuleRun& run, const Widget* target) const {
  if (target != nullptr && std::ranges::contains(run.widgets, target)) {
    return true;
  }
  return (run.accordionExpanded || run.accordionProgress > 0.0F)
      && m_pointer.inside
      && pointInsideNode(run.shell, m_pointer.x, m_pointer.y);
}

void BarHover::updateAccordions(InputArea* hoveredArea) {
  Widget* target = widgetFor(hoveredArea);

  bool changed = false;
  for (auto& lane : m_lanes) {
    for (auto& run : lane.runs) {
      if (!run.accordion || run.shell == nullptr) {
        run.accordionDelayTimer.stop();
        continue;
      }
      const bool want = wantsExpansion(run, target);
      if (want == run.accordionExpanded) {
        run.accordionDelayTimer.stop();
        continue;
      }
      if (!want) {
        // Collapse stays immediate; a pending expand is void once the pointer leaves.
        run.accordionDelayTimer.stop();
        animateAccordion(run, false);
        changed = true;
        continue;
      }
      // Expand honors accordion_delay_ms: arm a one-shot and re-verify hover when it fires, so a
      // pointer that already moved on never unfolds the group.
      if (run.accordionDelayMs <= 0.0F) {
        animateAccordion(run, true);
        changed = true;
        continue;
      }
      if (run.accordionDelayTimer.active()) {
        continue;
      }
      run.accordionDelayTimer.start(std::chrono::milliseconds(static_cast<int>(run.accordionDelayMs)), [this, &run] {
        if (run.accordionExpanded || !wantsExpansion(run, widgetFor(m_input.hoveredArea()))) {
          return;
        }
        animateAccordion(run, true);
        m_requestLayout();
      });
    }
  }
  // animate() only queues; the first tick needs a frame requested here.
  if (changed) {
    m_requestLayout();
  }
}

void BarHover::animatePeek(Widget& widget, bool expanded) {
  widget.setPeekExpanded(expanded);
  m_animations.cancelForOwner(widget.peekAnimationOwner());
  m_animations.animate(
      widget.peekProgress(), expanded ? 1.0F : 0.0F, static_cast<float>(kBarRevealDurationMs), Easing::EaseOutCubic,
      [this, &widget](float progress) {
        widget.setPeekProgress(progress);
        m_requestLayout();
      },
      {}, widget.peekAnimationOwner()
  );
  // animate() only queues; the first tick needs a frame requested here.
  m_requestLayout();
}

void BarHover::updatePeek(Widget* target) {
  if (target != nullptr && !target->peekEnabled()) {
    target = nullptr;
  }
  if (target == m_peek) {
    return;
  }
  m_peekDelayTimer.stop();
  // Collapse stays immediate; a pending reveal is void once the pointer moves on.
  if (m_peek != nullptr && m_peek->peekExpanded()) {
    animatePeek(*m_peek, false);
  }
  m_peek = target;
  if (target == nullptr) {
    return;
  }
  if (target->peekDelayMs() <= 0.0F) {
    animatePeek(*target, true);
    return;
  }
  m_peekDelayTimer.start(std::chrono::milliseconds(static_cast<int>(target->peekDelayMs())), [this] {
    Widget* now = widgetFor(m_input.hoveredArea());
    if (now == nullptr || now != m_peek || now->peekExpanded()) {
      return;
    }
    animatePeek(*now, true);
  });
}
