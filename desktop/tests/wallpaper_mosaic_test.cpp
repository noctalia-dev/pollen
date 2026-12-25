#include "shell/wallpaper/panel/wallpaper_mosaic_layout.h"
#include "test_check.h"

#include <array>
#include <cmath>
#include <vector>

namespace {
  using namespace wallpaper::mosaic;

  void checkHoneycomb() {
    const auto layout = arrange(1200, 620, 50, 1);
    const auto index = layout.start(2) + 2;
    const auto center = layout.cell(index);
    const auto above = layout.start(1) + 1;
    const auto below = layout.start(3) + 1;
    for (auto neighbor : {index - 1, index + 1, above, above + 1, below, below + 1}) {
      const auto cell = layout.cell(neighbor);
      const float dx = cell.x - center.x;
      const float dy = cell.y - center.y;
      TEST_NEAR(std::hypot(dx, dy), layout.pitch, 0.001F);
      const float nearEdge = (0.5F - imageInset) * liftScale - 0.001F;
      TEST_CHECK(center.contains(center.x + nearEdge * dx, center.y + nearEdge * dy, layout.pitch));
      TEST_CHECK(!cell.contains(center.x + nearEdge * dx, center.y + nearEdge * dy, layout.pitch));
      // Sample across each shared side, including near its two ends.
      for (float along : {-0.21F, 0.0F, 0.21F}) {
        const float x = center.x + 0.5F * dx - along * dy;
        const float y = center.y + 0.5F * dy + along * dx;
        TEST_CHECK(!center.contains(x, y, layout.pitch));
        TEST_CHECK(!cell.contains(x, y, layout.pitch));
        TEST_CHECK(center.contains(x - dx * 0.02F, y - dy * 0.02F, layout.pitch));
        TEST_CHECK(cell.contains(x + dx * 0.02F, y + dy * 0.02F, layout.pitch));
      }
    }
  }

  void checkLayout(float width, float viewport, std::size_t count) {
    const auto layout = arrange(width, viewport, count, 1);
    TEST_CHECK(layout.count == count);
    if (!count) {
      TEST_CHECK(layout.rows() == 0);
      TEST_CHECK(layout.width == width && layout.height == viewport);
      TEST_CHECK(!layout.neighbor(0, 0, 1));
      return;
    }
    const auto pitch = layout.pitch;
    for (std::size_t i = 0; i < count; ++i) {
      const auto cell = layout.cell(i);
      const auto row = layout.rowOf(i);
      const auto dx = pitch * 0.5F * liftScale;
      const auto dy = pitch * halfHeight * liftScale;
      TEST_CHECK(cell.x >= dx && cell.x + dx <= width && cell.y >= dy && cell.y + dy <= layout.height);
      TEST_CHECK(cell.contains(cell.x, cell.y, pitch));
      if (i != layout.start(row)) {
        const auto previous = layout.cell(i - 1);
        TEST_NEAR(cell.y, previous.y, 0.001F);
        TEST_NEAR(cell.x - previous.x, pitch, 0.001F);
      } else if (row > 0) {
        const auto above = layout.cell(layout.start(row - 1));
        const float shift = (cell.x - above.x) / pitch - 0.5F;
        TEST_NEAR(shift, std::round(shift), 0.001F);
        TEST_NEAR(cell.y - above.y, pitch * rowSpacing, 0.01F);
      }
    }

    // Every picture must be reachable by keyboard, including short final rows.
    std::vector<std::size_t> reached{0};
    for (std::size_t i = 0; i < reached.size(); ++i) {
      for (const auto& dir : std::array<std::array<int, 2>, 4>{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}}) {
        if (auto next = layout.neighbor(reached[i], dir[0], dir[1]); next && !std::ranges::contains(reached, *next)) {
          reached.push_back(*next);
        }
      }
    }
    TEST_CHECK(reached.size() == count);
  }

  void checkScrollWindow() {
    constexpr float viewport = 560;
    const auto layout = arrange(1250, viewport, 5000, 1);
    TEST_CHECK(layout.height > viewport);
    const auto [first, end] = layout.visible(0, viewport);
    TEST_CHECK(first == 0 && end < layout.count);
    const auto [middle, after] = layout.visible(3 * layout.pitch, viewport);
    TEST_CHECK(middle > 0 && middle < end && after > end);
    const auto [last, limit] = layout.visible(layout.height - viewport, viewport);
    TEST_CHECK(last > after && limit == layout.count);
  }
} // namespace

int main() {
  checkHoneycomb();
  for (std::size_t count = 0; count <= 100; ++count) {
    checkLayout(1216, 560, count);
    checkLayout(720, 1100, count);
    checkLayout(3440, 1220, count);
  }
  const auto wide = arrange(2496, 1280, 24, 1);
  TEST_CHECK(wide.rowSize(wide.rows() - 1) > 1);
  checkScrollWindow();
  return 0;
}
