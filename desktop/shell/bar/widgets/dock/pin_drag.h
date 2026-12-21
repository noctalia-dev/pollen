#pragma once

#include "core/timer_manager.h"
#include "shell/bar/widgets/dock/geometry.h"

namespace shell::dock {
  class PinDrag {
  public:
    void press(std::size_t index, float pointer);
    void move(float pointer, float scale, std::span<const LensItem> pins);
    void finish(bool park);
    void cancel();
    bool owns(std::size_t index) const { return m_held && index == source; }
    bool dragging() const { return m_held && m_moved; }
    bool suppressClick() const { return m_moved || m_armed; }
    float shift(std::size_t index, std::span<const LensItem> pins) const;

    std::size_t source = 0;
    std::size_t target = 0;

  private:
    Timer m_hold;
    float m_start = 0;
    float m_delta = 0;
    bool m_held = false;
    bool m_armed = false;
    bool m_moved = false;
    bool m_parked = false;
  };
} // namespace shell::dock
