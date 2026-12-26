#include "core/ui_phase.h"
#include "shell/bar/interaction.h"
#include "test_check.h"

#include <array>

namespace {
  void accordionHover(bool vertical, bool opensBefore) {
    using namespace bar_interaction;
    Node clock, caffeine;
    auto place = [vertical](Node& node, float pos, float size) {
      node.setPosition(vertical ? 0 : pos, vertical ? pos : 0);
      node.setSize(vertical ? 16 : size, vertical ? size : 16);
    };
    place(clock, opensBefore ? 22 : 0, 44);
    place(caffeine, opensBefore ? 0 : 50, 16);
    const auto members = opensBefore ? std::array{&caffeine, &clock} : std::array{&clock, &caffeine};

    // The clock owns the closed pill, then only its segment once the 6 px gap is revealed.
    Box box;
    for (float revealed : {0.F, 3.F, 6.F, 12.F, 21.F, 22.F, 12.F, 0.F}) {
      caffeine.setHitTestVisible(revealed == 22.F);
      const Span shell = opensBefore ? Span{16.F - revealed, 72.F} : Span{-6.F, 50.F + revealed};
      partition(
          members, vertical, shell, [](Node* node) { return node; },
          [&](Node* node, Span slice) {
            if (node != &clock) {
              return;
            }
            slice = anchorSegment(slice, bounds(clock, vertical), shell, revealed, opensBefore);
            extend(clock, vertical, slice);
            highlightSegment(
                box, vertical, {slice.start - shell.start, slice.end - shell.start}, shell.size(), 26.F, 13.F, 0.F, 1.F
            );
          }
      );
      const auto paint = bounds(box, vertical);
      const auto hit = clock.hitTestOutset();
      const float extra = vertical ? hit.top + hit.bottom : hit.left + hit.right;
      TEST_NEAR(paint.size(), 44.F + extra, 0.001F);
      if (revealed == 0.F) {
        TEST_NEAR(paint.size(), shell.size(), 0.001F);
      } else if (revealed < 6.F) {
        TEST_CHECK(paint.size() > 53.F && paint.size() < 56.F);
      } else {
        TEST_NEAR(paint.size(), 53.F, 0.001F);
      }
      TEST_NEAR(opensBefore ? shell.size() - paint.end : paint.start, 0.F, 0.001F);
      if (revealed > 6.F) {
        const auto icon = bounds(caffeine, vertical);
        TEST_CHECK(opensBefore ? paint.start + shell.start >= icon.end : paint.end + shell.start <= icon.start);
      }
    }
  }
} // namespace

int main() {
  using namespace bar_interaction;
  UiPhaseScope layout(UiPhase::Layout);
  Box highlightBox;
  highlightIcon(highlightBox, 16.F, 0.F, 1.F);
  for (const float scale : {0.F, .5F, 2.F, 1.F}) {
    Style::setCornerRadiusScale(scale);
    TEST_CHECK(highlightBox.style().radius == Radii(4.F * scale));
    Box segment;
    highlightSegment(segment, false, {0.F, 32.F}, 64.F, 26.F, 10.F * scale, 0.F, 1.F);
    TEST_NEAR(segment.style().radius.tl, 10.F * scale, 0.001F);
    TEST_NEAR(segment.style().radius.tr, Style::radiusSm * scale, 0.001F);
  }

  for (bool vertical : {false, true}) {
    accordionHover(vertical, false);
    accordionHover(vertical, true);
    Node slot, section;
    slot.setPosition(100, 100);
    slot.setSize(200, 200);
    auto* widget = section.addChild(std::make_unique<Node>());
    widget->setSize(40, 40);
    auto* inactive = section.addChild(std::make_unique<Node>());
    inactive->setSize(200, 200);
    inactive->setVisible(false);
    TEST_NEAR(occupied(slot, section, vertical).end, 140.F, 0.001F);
    section.setPosition(160, 160);
    TEST_NEAR(occupied(slot, section, vertical).start, 260.F, 0.001F);
    section.setPosition(-10, -10);
    TEST_NEAR(occupied(slot, section, vertical).start, 100.F, 0.001F);
    TEST_NEAR(occupied(slot, section, vertical).end, 130.F, 0.001F);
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

      // A tray icon paints in its own local space, not in the shell's.
      highlightSegment(icon, vertical, {0.F, 28.F}, 28.F, 26.F, 13.F, 1.F, 1.F, 6.F, 5.F);
      TEST_NEAR(bounds(icon, vertical).start, -5.F, 0.001F);
      TEST_NEAR(bounds(icon, vertical).size(), 26.F, 0.001F);
      TEST_NEAR(bounds(icon, !vertical).start, -4.F, 0.001F);
      highlightSegment(icon, vertical, {0.F, 22.F + gap / 2}, 44.F + gap, 26.F, 13.F, 1.F, 1.F, 6.F, 5.F);
      TEST_NEAR(bounds(icon, vertical).end, 16.F + gap / 2, 0.001F);
    }
  }
}
