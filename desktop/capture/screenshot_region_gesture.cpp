#include "capture/screenshot_region_gesture.h"

#include "core/input/key_symbols.h"
#include "cursor-shape-v1-client-protocol.h"

#include <cmath>

namespace capture {
  namespace {

    // Right-button resize zones: outer thirds of each axis pick the matching edge or corner.
    DragMode hitTestRegionThirds(double x, double y, double x0, double y0, double x1, double y1, double margin) {
      if (x < x0 - margin || x > x1 + margin || y < y0 - margin || y > y1 + margin) {
        return DragMode::None;
      }

      const double thirdW = (x1 - x0) / 3.0;
      const double thirdH = (y1 - y0) / 3.0;
      const bool left = x < x0 + thirdW;
      const bool right = x >= x1 - thirdW;
      const bool top = y < y0 + thirdH;
      const bool bottom = y >= y1 - thirdH;

      if (left && top) {
        return DragMode::TopLeftCorner;
      }
      if (right && top) {
        return DragMode::TopRightCorner;
      }
      if (left && bottom) {
        return DragMode::BottomLeftCorner;
      }
      if (right && bottom) {
        return DragMode::BottomRightCorner;
      }
      if (top) {
        return DragMode::TopEdge;
      }
      if (bottom) {
        return DragMode::BottomEdge;
      }
      if (left) {
        return DragMode::LeftEdge;
      }
      if (right) {
        return DragMode::RightEdge;
      }
      return DragMode::None;
    }

  } // namespace

  DragMode hitTestSelection(double x, double y, double x0, double y0, double x1, double y1, double margin) {
    const bool withinX = x >= x0 - margin && x <= x1 + margin;
    const bool withinY = y >= y0 - margin && y <= y1 + margin;

    if (!withinX || !withinY) {
      return DragMode::None;
    }

    const double distLeft = std::abs(x - x0);
    const double distRight = std::abs(x - x1);
    const double distTop = std::abs(y - y0);
    const double distBottom = std::abs(y - y1);

    bool nearLeft = distLeft <= margin;
    bool nearRight = distRight <= margin;
    bool nearTop = distTop <= margin;
    bool nearBottom = distBottom <= margin;

    // Narrow selections can overlap opposing hit zones; bind the pointer to the nearer edge.
    if (nearLeft && nearRight) {
      if (distLeft < distRight) {
        nearRight = false;
      } else {
        nearLeft = false;
      }
    }
    if (nearTop && nearBottom) {
      if (distTop < distBottom) {
        nearBottom = false;
      } else {
        nearTop = false;
      }
    }

    if (nearTop && nearLeft) {
      return DragMode::TopLeftCorner;
    }
    if (nearTop && nearRight) {
      return DragMode::TopRightCorner;
    }
    if (nearBottom && nearLeft) {
      return DragMode::BottomLeftCorner;
    }
    if (nearBottom && nearRight) {
      return DragMode::BottomRightCorner;
    }

    if (nearTop && x >= x0 && x <= x1) {
      return DragMode::TopEdge;
    }
    if (nearBottom && x >= x0 && x <= x1) {
      return DragMode::BottomEdge;
    }
    if (nearLeft && y >= y0 && y <= y1) {
      return DragMode::LeftEdge;
    }
    if (nearRight && y >= y0 && y <= y1) {
      return DragMode::RightEdge;
    }

    if (x > x0 && x < x1 && y > y0 && y < y1) {
      return DragMode::Move;
    }

    return DragMode::None;
  }

  DragMode regionPressGesture(const RegionPress& press) {
    if (press.confirming && (!press.modifierMode || press.modifierHeld)) {
      if (!press.modifierMode) {
        // A plain drag hits edges/corners/interior; outside starts a new selection.
        const DragMode mode = hitTestSelection(press.x, press.y, press.x0, press.y0, press.x1, press.y1, press.margin);
        return mode == DragMode::None ? DragMode::NewSelection : mode;
      }
      if (!press.rightButton) {
        // Modifier + left drag moves the region from anywhere.
        return DragMode::Move;
      }
      // Modifier + right drag resizes from the outer thirds; the center does nothing.
      return hitTestRegionThirds(press.x, press.y, press.x0, press.y0, press.x1, press.y1, press.margin);
    }
    return press.rightButton ? DragMode::None : DragMode::NewSelection;
  }

  bool isRegionConfirmKey(std::uint32_t sym, bool spaceModifier) {
    return KeySymbol::isEnter(sym) || (!spaceModifier && KeySymbol::isSpace(sym));
  }

  std::uint32_t regionCursorShape(DragMode mode) {
    switch (mode) {
    case DragMode::TopEdge:
    case DragMode::BottomEdge:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE;
    case DragMode::LeftEdge:
    case DragMode::RightEdge:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE;
    case DragMode::TopLeftCorner:
    case DragMode::BottomRightCorner:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE;
    case DragMode::TopRightCorner:
    case DragMode::BottomLeftCorner:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE;
    case DragMode::Move:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALL_SCROLL;
    default:
      return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR;
    }
  }

  void RegionDrag::begin(DragMode pressMode, double x, double y, bool relative) {
    mode = pressMode;
    if (mode == DragMode::NewSelection) {
      startX = x;
      startY = y;
      currentX = x;
      currentY = y;

      cursorX = x;
      cursorY = y;
      resizeBaseX = 0.0;
      resizeBaseY = 0.0;
    } else if (mode == DragMode::Move) {
      moveOffsetX = x;
      moveOffsetY = y;
    } else {
      // Calculate anchors (the opposite side of what we are dragging)
      const double x0 = std::min(startX, currentX);
      const double y0 = std::min(startY, currentY);
      const double x1 = std::max(startX, currentX);
      const double y1 = std::max(startY, currentY);

      resizeBaseX = 0.0;
      resizeBaseY = 0.0;

      if (mode == DragMode::LeftEdge || mode == DragMode::TopLeftCorner || mode == DragMode::BottomLeftCorner) {
        startX = x1;
        resizeBaseX = x0 - x;
        // Modifier resize keeps the edge relative to the grab point; plain drag snaps to it.
        currentX = relative ? x0 : x;
      } else if (
          mode == DragMode::RightEdge || mode == DragMode::TopRightCorner || mode == DragMode::BottomRightCorner
      ) {
        startX = x0;
        resizeBaseX = x1 - x;
        currentX = relative ? x1 : x;
      }

      if (mode == DragMode::TopEdge || mode == DragMode::TopLeftCorner || mode == DragMode::TopRightCorner) {
        startY = y1;
        resizeBaseY = y0 - y;
        currentY = relative ? y0 : y;
      } else if (
          mode == DragMode::BottomEdge || mode == DragMode::BottomLeftCorner || mode == DragMode::BottomRightCorner
      ) {
        startY = y0;
        resizeBaseY = y1 - y;
        currentY = relative ? y1 : y;
      }

      cursorX = x;
      cursorY = y;
    }
  }

  void RegionDrag::update(double x, double y, bool relative) {
    if (mode == DragMode::Move) {
      const double deltaX = x - moveOffsetX;
      const double deltaY = y - moveOffsetY;

      startX += deltaX;
      currentX += deltaX;
      startY += deltaY;
      currentY += deltaY;

      moveOffsetX = x;
      moveOffsetY = y;
    } else {
      const bool resizeX = mode != DragMode::TopEdge && mode != DragMode::BottomEdge;
      const bool resizeY = mode != DragMode::LeftEdge && mode != DragMode::RightEdge;
      if (resizeX) {
        // Relative resize keeps the grabbed edge; other modes track the pointer.
        currentX = x + (relative ? resizeBaseX : 0.0);
      }
      if (resizeY) {
        currentY = y + (relative ? resizeBaseY : 0.0);
      }

      cursorX = x;
      cursorY = y;
    }
  }

} // namespace capture
