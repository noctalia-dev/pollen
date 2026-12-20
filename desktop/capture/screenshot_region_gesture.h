#pragma once

#include <cstdint>

namespace capture {

  // Hitbox size around a region's edges, in pixels.
  inline constexpr double kRegionHandleMargin = 15.0;

  enum class DragMode {
    None,
    NewSelection,
    TopEdge,
    BottomEdge,
    LeftEdge,
    RightEdge,
    TopLeftCorner,
    TopRightCorner,
    BottomLeftCorner,
    BottomRightCorner,
    Move
  };

  struct RegionPress {
    bool confirming = false;   // a region is awaiting confirmation
    bool modifierMode = false; // region_modifier is not "none"
    bool modifierHeld = false;
    bool rightButton = false;
    double x = 0.0;
    double y = 0.0;
    // Normalized bounds of the region awaiting confirmation.
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
    // Hitbox size around the region's edges.
    double margin = kRegionHandleMargin;
  };

  // The selection rectangle being drawn, moved or resized, in global logical coordinates. `start` is the
  // anchor corner and `current` the corner under the pointer.
  struct RegionDrag {
    DragMode mode = DragMode::None;
    double startX = 0.0;
    double startY = 0.0;
    double currentX = 0.0;
    double currentY = 0.0;
    double cursorX = 0.0;
    double cursorY = 0.0;
    double moveOffsetX = 0.0;
    double moveOffsetY = 0.0;
    // Edge-to-pointer grab offset at press, so relative resize follows the pointer.
    double resizeBaseX = 0.0;
    double resizeBaseY = 0.0;

    // Starts `pressMode` at the pointer. With `relative` (modifier mode) a resized edge keeps its grab
    // offset; otherwise it snaps to the pointer.
    void begin(DragMode pressMode, double x, double y, bool relative);
    void update(double x, double y, bool relative);
  };

  // Edge, corner, or interior of the region under the pointer; None outside it.
  DragMode hitTestSelection(double x, double y, double x0, double y0, double x1, double y1, double margin);

  // Gesture a button press starts; None ignores the press.
  DragMode regionPressGesture(const RegionPress& press);

  // Whether a key press confirms a region with the default outputs. Space stops confirming
  // while it is the move/resize modifier.
  bool isRegionConfirmKey(std::uint32_t sym, bool spaceModifier);

  // wp_cursor_shape for a drag mode or hover hit zone.
  std::uint32_t regionCursorShape(DragMode mode);

} // namespace capture
