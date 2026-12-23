#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

class CaretStops;
class EditBuffer;

// Selecting text with the pointer: a press places the caret, a double press selects the word and a
// triple press the line. A drag extends the selection by the unit it started with.
class PointerSelection {
public:
  explicit PointerSelection(EditBuffer& buffer) : m_buffer(buffer) {}

  // `byte` is the text position under the pointer, `x` and `y` are its coordinates in the control.
  void press(const CaretStops& stops, std::size_t byte, float x, float y, std::uint32_t button);
  void drag(const CaretStops& stops, std::size_t byte);

private:
  enum class Unit : std::uint8_t { Character, Word, Line };

  EditBuffer& m_buffer;
  Unit m_unit = Unit::Character;
  // Bounds of the unit selected on the multi-click that started the drag; motion
  // expands the selection to include the unit under the pointer.
  std::size_t m_pivotStart = 0;
  std::size_t m_pivotEnd = 0;
  // Primary presses in the current multi-click window; 0 after another button.
  int m_clickCount = 0;
  std::chrono::steady_clock::time_point m_lastPressTime;
  float m_lastPressX = 0.0F;
  float m_lastPressY = 0.0F;
};
