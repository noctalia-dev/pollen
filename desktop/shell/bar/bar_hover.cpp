#include "shell/bar/bar_hover.h"

#include "render/animation/animation_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/bar/bar_hit_test.h"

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
  m_pinnedRun = nullptr;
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

Widget* BarHover::hoverTarget(InputArea* hoveredArea) {
  if (m_pinnedRun != nullptr) {
    Widget* anchor = m_pinnedRun->accordionAnchor;
    if (m_pointer.inside
        && m_pointer.x == m_pinPosition.x
        && m_pointer.y == m_pinPosition.y
        && anchor != nullptr
        && (m_pinnedTarget == nullptr || m_pinnedTarget == anchor)
        && !anchor->barPointerSuppressed()
        && anchor->outerNode()->visible()
        && anchor->outerNode()->participatesInLayout()) {
      return m_pinnedTarget;
    }
    m_pinnedRun = nullptr;
  }
  return widgetFor(hoveredArea);
}

void BarHover::collapse() {
  m_pinnedRun = nullptr;
  update(nullptr);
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

void BarHover::animateAccordion(BarWidgetRun& run, bool expanded) {
  run.accordionExpanded = expanded;
  const float target = expanded ? 1.0F : 0.0F;
  if (run.accordionDurationMs > 0 && run.accordionAnimId && m_animations.retargetSpring(run.accordionAnimId, target)) {
    return;
  }
  m_animations.cancelForOwner(run.shell);
  const auto apply = [this, &run](float progress) {
    run.accordionProgress = progress;
    m_requestLayout();
  };
  const auto complete = [this, &run] {
    run.accordionAnimId = 0;
    if (run.accordionExpanded && m_pinnedRun == &run) {
      // Start the peek delay only after the accordion has reached its final size.
      m_pinnedRun = nullptr;
      update(m_input.hoveredArea());
    }
  };
  if (run.accordionDurationMs <= 0) {
    apply(target);
    complete();
    return;
  }
  // A unit step settles in about 12.1 time constants.
  const double frequency = 12100.0 / run.accordionDurationMs;
  run.accordionAnimId =
      m_animations.animateSpring({run.accordionProgress}, target, {frequency * frequency}, apply, complete, run.shell);
}

// Once triggered, keep the accordion open across gaps and padding, even during its delay.
bool BarHover::wantsExpansion(const BarWidgetRun& run, const Widget* target) const {
  if (target != nullptr) {
    return target->barShell() == run.shell;
  }
  return (run.accordionExpanded || run.accordionProgress > 0.0F || run.accordionDelayTimer.active())
      && m_pointer.inside
      && pointInsideNode(run.shell, m_pointer.x, m_pointer.y);
}

void BarHover::update(InputArea* hoveredArea) {
  Widget* target = hoverTarget(hoveredArea);

  bool changed = false;
  for (auto& lane : m_lanes) {
    for (auto& run : lane.runs) {
      if (!run.accordion || run.shell == nullptr) {
        run.accordionDelayTimer.stop();
        continue;
      }
      const bool want = wantsExpansion(run, target);
      if (want && (!run.accordionExpanded || run.accordionProgress < 1.0F)) {
        m_pinnedRun = &run;
        m_pinnedTarget = target != nullptr ? run.accordionAnchor : nullptr;
        m_pinPosition = m_pointer;
      } else if (!want && m_pinnedRun == &run) {
        m_pinnedRun = nullptr;
      }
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
      if (run.accordionDelayMs <= 0.0F || run.accordionProgress > 0.0F) {
        animateAccordion(run, true);
        changed = true;
        continue;
      }
      if (run.accordionDelayTimer.active()) {
        continue;
      }
      run.accordionDelayTimer.start(std::chrono::milliseconds(static_cast<int>(run.accordionDelayMs)), [this, &run] {
        if (run.accordionExpanded || !m_pointer.inside || !wantsExpansion(run, hoverTarget(m_input.hoveredArea()))) {
          return;
        }
        animateAccordion(run, true);
        m_requestLayout();
      });
    }
  }
  // Request the first frame before the spring starts advancing.
  if (changed) {
    m_requestLayout();
  }
  const bool revealing =
      m_pinnedRun != nullptr && (!m_pinnedRun->accordionExpanded || m_pinnedRun->accordionProgress < 1.0F);
  updateHighlight(revealing ? m_pinnedRun->accordionAnchor : target);
  updatePeek(revealing ? nullptr : target);
}

void BarHover::animatePeek(Widget& widget, bool expanded) {
  widget.setPeekExpanded(expanded);
  const float target = expanded ? 1.0F : 0.0F;
  if (!widget.m_peekAnimId || !m_animations.retargetSpring(widget.m_peekAnimId, target)) {
    m_animations.cancelForOwner(widget.peekAnimationOwner());
    widget.m_peekAnimId = m_animations.animateSpring(
        {widget.peekProgress()}, target, kControlSpring,
        [this, &widget](float progress) {
          widget.setPeekProgress(progress);
          m_requestLayout();
        },
        [&widget] { widget.m_peekAnimId = 0; }, widget.peekAnimationOwner()
    );
  }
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
  if (target->peekDelayMs() <= 0.0F || target->peekProgress() > 0.0F) {
    animatePeek(*target, true);
    return;
  }
  m_peekDelayTimer.start(std::chrono::milliseconds(static_cast<int>(target->peekDelayMs())), [this] {
    Widget* now = hoverTarget(m_input.hoveredArea());
    if (!m_pointer.inside || now == nullptr || now != m_peek || now->peekExpanded()) {
      return;
    }
    animatePeek(*now, true);
  });
}
