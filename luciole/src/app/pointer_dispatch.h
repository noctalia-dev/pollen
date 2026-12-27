#pragma once

#include "render/scene/input_dispatcher.h"
#include "wayland/wayland_seat.h"

// Hands a surface's pointer event to the dispatcher of the scene on it.
inline void dispatchPointerEvent(InputDispatcher& dispatcher, const PointerEvent& event) {
  const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
  switch (event.type) {
  case PointerEvent::Type::Enter:
    dispatcher.pointerEnter(x, y, event.serial);
    break;
  case PointerEvent::Type::Leave:
    dispatcher.pointerLeave();
    break;
  case PointerEvent::Type::Motion:
    dispatcher.pointerMotion(x, y, event.serial);
    break;
  case PointerEvent::Type::Button:
    dispatcher.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
    break;
  case PointerEvent::Type::Axis:
    dispatcher.pointerAxis(
        x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
        event.axisGestureSerial
    );
    break;
  }
}
