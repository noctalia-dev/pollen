#pragma once

#include "core/timer_manager.h"
#include "system/brightness/brightness_service.h"

#include <chrono>
#include <optional>
#include <string>
#include <utility>

namespace control_center {

  // Keep the thumb responsive while limiting backlight writes during a drag.
  class BrightnessAdjustment {
  public:
    explicit BrightnessAdjustment(BrightnessService* service) : m_service(service) {}

    void queue(const BrightnessDisplay& display, float value) {
      if (!display.controllable) {
        return;
      }
      m_pending = Pending{display.id, value};
      const auto elapsed = std::chrono::steady_clock::now() - m_lastWrite;
      if (elapsed >= kInterval) {
        flush();
      } else if (!m_timer.active()) {
        m_timer.start(std::chrono::ceil<std::chrono::milliseconds>(kInterval - elapsed), [this] { flush(); });
      }
    }

    void flush() {
      m_timer.stop();
      const auto pending = std::exchange(m_pending, std::nullopt);
      if (!pending || !m_service) {
        return;
      }
      const auto* display = m_service->findDisplay(pending->id);
      if (display && display->controllable) {
        m_lastWrite = std::chrono::steady_clock::now();
        m_service->setBrightness(pending->id, pending->value);
      }
    }

    float value(const BrightnessDisplay& display) const {
      return m_pending && m_pending->id == display.id ? m_pending->value : display.brightness;
    }

  private:
    struct Pending {
      std::string id;
      float value;
    };
    static constexpr auto kInterval = std::chrono::milliseconds(16);
    BrightnessService* m_service;
    std::optional<Pending> m_pending;
    std::chrono::steady_clock::time_point m_lastWrite;
    Timer m_timer;
  };

} // namespace control_center
