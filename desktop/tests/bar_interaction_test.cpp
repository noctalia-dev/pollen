#include "core/ui_phase.h"
#include "shell/bar/interaction.h"
#include "shell/bar/reorder_geometry.h"
#include "shell/controls/reorder.h"
#include "test_check.h"
#include "wayland/wayland_seat.h"

#include <array>
#include <linux/input-event-codes.h>

namespace {
  void editTargets() {
    using shell::reorder::Position;
    const pollen::desktop::bar::ReorderGeometry geometry{
        .items = {{{0, 2}, {10, 0, 40, 30}, nullptr}, {{0, 2}, {10, 0, 40, 30}, nullptr}},
        .targets = {{{0, 2}, {0, 0, 30, 30}, {}}, {{0, 3}, {30, 0, 50, 30}, {}}, {{1, 0}, {0, 30, 30, 90}, {}}},
    };
    const auto before = geometry.editTarget(15, 10);
    const auto after = geometry.editTarget(30, 10);
    TEST_CHECK(before && before->insertion == Position{0, 2} && before->item == Position{0, 2});
    TEST_CHECK(after && after->insertion == Position{0, 3} && after->item == before->item);
    const auto gap = geometry.editTarget(50, 10);
    TEST_CHECK(gap && !gap->item && gap->insertion == after->insertion);
    const auto empty = geometry.editTarget(15, 90);
    TEST_CHECK(empty && !empty->item && empty->insertion == Position{1, 0});
    TEST_CHECK(!geometry.editTarget(80, 10));
  }

  void reorderOverlay() {
    using namespace shell::reorder;
    using Type = PointerEvent::Type;
    Node root;
    root.setSize(500, 500);
    auto* first = root.addChild(std::make_unique<Node>());
    auto* second = root.addChild(std::make_unique<Node>());
    first->setSize(40, 40);
    second->setSize(40, 40);
    second->setPosition(40, 0);
    const std::array items{Item{{0, 2}, {0, 0, 40, 40}, first}, Item{{0, 4}, {40, 0, 40, 40}, second}};
    Overlay overlay(root, 1.F, {}, [](Move move) { return move.to != Position{0, 2}; });
    auto pointer = [&](Type type, double x, double y, bool pressed = false) {
      return overlay.onPointerEvent({.type = type, .sx = x, .sy = y, .button = BTN_LEFT, .pressed = pressed});
    };
    auto press = [&] {
      TEST_CHECK(!pointer(Type::Enter, 10, 10));
      TEST_CHECK(!pointer(Type::Button, 10, 10, true));
      TEST_CHECK(overlay.active());
    };
    auto drop = [&](Target target, double x, double y) {
      overlay.sync(items, std::span{&target, 1});
      press();
      TEST_CHECK(!pointer(Type::Motion, x, y));
      overlay.sync(items, std::span{&target, 1});
      const auto move = pointer(Type::Button, x, y);
      TEST_CHECK(move && move->from == items.front().position && move->to == target.position);
      TEST_CHECK(!overlay.active());
      TEST_CHECK(!pointer(Type::Button, x, y));
    };
    drop({{0, 5}, {40, 0, 450, 40}, {80, 0, 2, 40}}, 420, 10);
    drop({{1, 3}, {0, 40, 40, 200}, {0, 60, 40, 2}}, 10, 120);
    drop({{0, 6}, {0, 40, 80, 40}, {0, 40, 80, 2}}, 70, 60);
    const std::array targets{
        Target{{0, 2}, {0, 0, 40, 40}, {0, 0, 2, 40}}, Target{{1, 0}, {40, 0, 40, 40}, {60, 0, 2, 40}}
    };
    const std::array clickTarget{Target{{1, 1}, {0, 0, 80, 40}, {40, 0, 2, 40}}};
    overlay.sync(items, clickTarget);
    press();
    pointer(Type::Motion, 11, 10);
    TEST_CHECK(!pointer(Type::Button, 11, 10));
    overlay.sync(items, targets);
    press();
    pointer(Type::Motion, 60, 10);
    TEST_CHECK(!pointer(Type::Button, 20, 10));
    press();
    pointer(Type::Motion, 60, 10);
    TEST_CHECK(!pointer(Type::Button, 510, 10));
    press();
    pointer(Type::Motion, 60, 10);
    pointer(Type::Leave, 60, 10);
    TEST_CHECK(!overlay.active());
    TEST_CHECK(!pointer(Type::Button, 60, 10));
    press();
    pointer(Type::Motion, 60, 10);
    auto resized = items;
    resized.front().hit.width = 20;
    overlay.sync(resized, targets);
    TEST_CHECK(!overlay.active());
    TEST_CHECK(!pointer(Type::Button, 60, 10));
    press();
    pointer(Type::Motion, 60, 10);
    overlay.sync({}, targets);
    TEST_CHECK(!overlay.active());
    TEST_CHECK(!pointer(Type::Button, 60, 10));

    std::vector<std::string> from{"spacer", "spacer", "wifi"}, into{"spacer"};
    TEST_CHECK(!moveItem(from, 0, from, 2));
    TEST_CHECK(moveItem(from, 0, into, 1));
    TEST_CHECK(from == std::vector<std::string>{"spacer", "wifi"});
    TEST_CHECK(into == std::vector<std::string>{"spacer", "spacer"});
  }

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
  editTargets();
  reorderOverlay();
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
