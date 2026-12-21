#include "shell/bar/widgets/dock/pin_drag.h"

#include "ui/style.h"

#include <algorithm>
#include <cmath>

namespace shell::dock {
  void PinDrag::press(std::size_t index, float pointer) {
    cancel();
    source = target = index;
    m_start = pointer;
    m_held = true;
    m_hold.start(std::chrono::milliseconds(300), [this] { m_armed = true; });
  }

  void PinDrag::move(float pointer, float scale, std::span<const LensItem> pins) {
    const float delta = pointer - m_start;
    if (!m_moved && !m_armed && std::abs(delta) < Style::dragStartThreshold * scale) {
      return;
    }
    m_moved = true;
    m_hold.stop();
    const float center = pins[source].center;
    m_delta = std::clamp(delta, pins.front().center - center, pins.back().center - center);
    const auto nearest = std::ranges::min_element(pins, {}, [at = center + m_delta](const LensItem& pin) {
      return std::abs(pin.center - at);
    });
    target = static_cast<std::size_t>(nearest - pins.begin());
  }

  void PinDrag::finish(bool park) {
    m_hold.stop();
    m_held = false;
    m_parked = park;
  }

  void PinDrag::cancel() {
    finish(false);
    m_moved = m_armed = false;
  }

  float PinDrag::shift(std::size_t index, std::span<const LensItem> pins) const {
    if (!dragging() && !m_parked) {
      return 0;
    }
    if (index == source) {
      return m_parked ? pins[target].center - pins[source].center : m_delta;
    }
    if (index > source && index <= target) {
      return pins[index - 1].center - pins[index].center;
    }
    if (index < source && index >= target) {
      return pins[index + 1].center - pins[index].center;
    }
    return 0;
  }
} // namespace shell::dock
