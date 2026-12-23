#include "ui/controls/input/pointer_selection.h"

#include "ui/controls/input/caret_stops.h"
#include "ui/controls/input/edit_buffer.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace {

  constexpr auto kDoubleClickThreshold = std::chrono::milliseconds(400);
  constexpr float kDoubleClickDistance = 6.0F;

} // namespace

void PointerSelection::press(const CaretStops& stops, std::size_t byte, float x, float y, std::uint32_t button) {
  if (button == BTN_LEFT) {
    const auto now = std::chrono::steady_clock::now();
    const bool inMultiClickWindow = m_clickCount > 0
        && now - m_lastPressTime <= kDoubleClickThreshold
        && std::abs(x - m_lastPressX) <= kDoubleClickDistance
        && std::abs(y - m_lastPressY) <= kDoubleClickDistance;
    m_clickCount = inMultiClickWindow && m_clickCount < 3 ? m_clickCount + 1 : 1;
    m_lastPressTime = now;
    m_lastPressX = x;
    m_lastPressY = y;
  } else {
    m_clickCount = 0;
  }

  if (m_clickCount == 2) {
    m_unit = Unit::Word;
    m_buffer.select(m_buffer.wordStart(byte), m_buffer.wordEnd(byte));
  } else if (m_clickCount == 3) {
    m_unit = Unit::Line;
    m_buffer.select(stops.lineStart(byte), stops.lineEnd(byte));
  } else {
    m_unit = Unit::Character;
    m_buffer.moveCaret(byte, false);
  }
  m_pivotStart = m_buffer.selectionStart();
  m_pivotEnd = m_buffer.selectionEnd();
}

void PointerSelection::drag(const CaretStops& stops, std::size_t byte) {
  if (m_unit == Unit::Character) {
    m_buffer.moveCaret(byte, true);
    return;
  }

  const bool word = m_unit == Unit::Word;
  const std::size_t unitStart = word ? m_buffer.wordStart(byte) : stops.lineStart(byte);
  const std::size_t unitEnd = word ? m_buffer.wordEnd(byte) : stops.lineEnd(byte);
  m_buffer.select(std::min(m_pivotStart, unitStart), std::max(m_pivotEnd, unitEnd));
}
