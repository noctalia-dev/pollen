#include "capture/screenshot_region_gesture.h"
#include "test_check.h"

#include <algorithm>

namespace {

  using capture::DragMode;
  using capture::RegionDrag;

  void testNewSelectionTracksPointer() {
    RegionDrag drag;
    drag.begin(DragMode::NewSelection, 10.0, 20.0, false);
    drag.update(110.0, 70.0, false);
    TEST_CHECK(drag.startX == 10.0 && drag.startY == 20.0);
    TEST_CHECK(drag.currentX == 110.0 && drag.currentY == 70.0);
  }

  void testMoveShiftsBothCorners() {
    RegionDrag drag;
    drag.begin(DragMode::NewSelection, 0.0, 0.0, false);
    drag.update(100.0, 50.0, false);
    drag.begin(DragMode::Move, 40.0, 20.0, false);
    drag.update(50.0, 25.0, false);
    TEST_CHECK(drag.startX == 10.0 && drag.startY == 5.0);
    TEST_CHECK(drag.currentX == 110.0 && drag.currentY == 55.0);
  }

  void testResizeAnchorsTheOppositeEdge() {
    RegionDrag drag;
    drag.begin(DragMode::NewSelection, 0.0, 0.0, false);
    drag.update(100.0, 50.0, false);

    // Plain resize snaps the grabbed edge to the pointer; the opposite edge stays.
    RegionDrag snapped = drag;
    snapped.begin(DragMode::LeftEdge, 3.0, 25.0, false);
    snapped.update(-20.0, 30.0, false);
    TEST_CHECK(std::min(snapped.startX, snapped.currentX) == -20.0);
    TEST_CHECK(std::max(snapped.startX, snapped.currentX) == 100.0);
    // An edge drag leaves the other axis alone.
    TEST_CHECK(snapped.startY == 0.0 && snapped.currentY == 50.0);

    // Relative resize keeps the grab offset: grabbing 3px inside the edge and moving 10px moves the edge 10px.
    RegionDrag relative = drag;
    relative.begin(DragMode::BottomRightCorner, 97.0, 47.0, true);
    relative.update(107.0, 57.0, true);
    TEST_CHECK(relative.startX == 0.0 && relative.startY == 0.0);
    TEST_CHECK(relative.currentX == 110.0 && relative.currentY == 60.0);
  }

} // namespace

int main() {
  testNewSelectionTracksPointer();
  testMoveShiftsBothCorners();
  testResizeAnchorsTheOppositeEdge();
  return 0;
}
