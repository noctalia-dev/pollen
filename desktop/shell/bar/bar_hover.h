#pragma once

#include "core/timer_manager.h"
#include "shell/bar/bar_lane.h"

#include <functional>
#include <span>
#include <unordered_map>

class AnimationManager;
class InputArea;
class InputDispatcher;

struct BarPointer {
  bool inside = false;
  // Last surface-local position.
  float x = 0.0F;
  float y = 0.0F;
};

// What a bar's widgets do while hovered: highlight pills, peek reveals and accordion groups.
class BarHover {
public:
  // Every reference must outlive this object.
  BarHover(
      AnimationManager& animations, const InputDispatcher& input, const BarPointer& pointer, std::span<BarLane> lanes,
      std::function<void()> requestLayout
  );

  // Forgets every widget before the lanes are filled again.
  void reset();
  void addWidget(Widget& widget);
  // Walks up from a node to the bar widget that owns it, if any.
  Widget* widgetFor(const Node* node) const;

  // Called on both pointer motion and dispatcher hover changes (including layout changes).
  void update(InputArea* hoveredArea);
  // The pointer left the bar.
  void collapse();

private:
  void updateHighlight(Widget* target);
  void updatePeek(Widget* target);
  void animatePeek(Widget& widget, bool expanded);
  Widget* hoverTarget(InputArea* hoveredArea);
  bool wantsExpansion(const BarCapsuleRun& run, const Widget* target) const;
  void animateAccordion(BarCapsuleRun& run, bool expanded);

  AnimationManager& m_animations;
  const InputDispatcher& m_input;
  const BarPointer& m_pointer;
  std::span<BarLane> m_lanes;
  std::function<void()> m_requestLayout;
  // Maps each widget's root node to its Widget so hover-change events resolve to the owning widget.
  std::unordered_map<const Node*, Widget*> m_widgetByRoot;
  Widget* m_highlighted = nullptr;
  // Layout can move another member under a stationary pointer during a reveal.
  BarCapsuleRun* m_pinnedRun = nullptr;
  Widget* m_pinnedTarget = nullptr; // null over a gap
  BarPointer m_pinPosition;
  // Peek-enabled widget that is revealed or waiting out its peek_delay_ms; null when none.
  Widget* m_peek = nullptr;
  Timer m_peekDelayTimer;
};
