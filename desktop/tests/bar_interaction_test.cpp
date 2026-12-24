#include "core/ui_phase.h"
#include "shell/bar/interaction.h"
#include "test_check.h"

#include <array>

int main() {
  using namespace bar_interaction;
  UiPhaseScope layout(UiPhase::Layout);
  for (bool vertical : {false, true}) {
    for (float gap : {0.F, 2.F, 4.F, 5.F, 6.F, 8.F, 12.F, 4.5F}) {
      Node first, hidden, last;
      first.setSize(16, 16);
      hidden.setVisible(false);
      last.setSize(20, 20);
      last.setPosition(vertical ? 0 : 16 + gap, vertical ? 16 + gap : 0);
      const std::array items{&first, &hidden, &last};
      partition(
          items, vertical, {-6, 42 + gap}, [](Node* n) { return n; },
          [&](Node* node, Span span) {
            TEST_CHECK(node != &hidden);
            extend(*node, vertical, span);
          }
      );
      const auto a = first.hitTestOutset();
      const auto b = last.hitTestOutset();
      TEST_NEAR(vertical ? a.bottom : a.right, gap / 2, 0.001F);
      TEST_NEAR(vertical ? b.top : b.left, gap / 2, 0.001F);
      TEST_NEAR(vertical ? a.top : a.left, 6.F, 0.001F);
      TEST_NEAR(vertical ? b.bottom : b.right, 6.F, 0.001F);

      Box icon;
      highlightIcon(icon, 16.F, gap * 0.5F, 1.F);
      TEST_NEAR(icon.x() + icon.width() / 2, 8.F, 0.001F);
      TEST_NEAR(icon.y() + icon.height() / 2, 8.F, 0.001F);
      TEST_CHECK(icon.width() == icon.height());
      TEST_CHECK(icon.width() <= 16.F + gap);

      // A tray icon paints in its own local space, not in the capsule's.
      highlightSegment(icon, vertical, {0.F, 28.F}, 28.F, 26.F, 13.F, 1.F, 1.F, 6.F, 5.F);
      TEST_NEAR(bounds(icon, vertical).start, -5.F, 0.001F);
      TEST_NEAR(bounds(icon, vertical).size(), 26.F, 0.001F);
      TEST_NEAR(bounds(icon, !vertical).start, -4.F, 0.001F);
      highlightSegment(icon, vertical, {0.F, 22.F + gap / 2}, 44.F + gap, 26.F, 13.F, 1.F, 1.F, 6.F, 5.F);
      TEST_NEAR(bounds(icon, vertical).end, 16.F + gap / 2, 0.001F);
    }
  }
}
