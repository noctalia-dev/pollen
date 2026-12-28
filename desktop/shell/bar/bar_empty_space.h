#pragma once

#include "render/scene/input_area.h"
#include "shell/bar/widget_action.h"

#include <cstdint>

struct BarConfig;
struct BarInstance;
struct PointerEvent;
namespace pollen::desktop::bar {
  class WidgetActionDispatcher;
}

// Gestures for the parts of one bar no widget covers. Positions are surface-local.
class BarEmptySpace {
public:
  void resolve(const BarConfig& config);
  // Runs the gesture's action wherever the point is. False when none ran.
  bool
  run(BarInstance& instance, pollen::desktop::bar::Gesture gesture, float sx, float sy,
      const pollen::desktop::bar::WidgetActionDispatcher& dispatcher) const;
  // These two do nothing on a widget.
  bool handleButton(
      BarInstance& instance, float sx, float sy, std::uint32_t button,
      const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
  ) const;
  bool handleAxis(
      BarInstance& instance, const PointerEvent& event, const pollen::desktop::bar::WidgetActionDispatcher& dispatcher
  );

private:
  pollen::desktop::bar::WidgetActionBindings m_bindings;
  // Never mounted in the scene; it is used only for its scroll-detent accumulator, so empty-space
  // scrolling quantizes like a widget.
  InputArea m_axisSink;
};
