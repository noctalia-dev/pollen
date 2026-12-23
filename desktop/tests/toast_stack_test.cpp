#include "shell/notification/stack.h"
#include "test_check.h"

int main() {
  using namespace toast_stack;
  const Area top{.bottom = 400, .gap = 10};
  const Area bottom{.bottom = 400, .gap = 10, .fromBottom = true};

  // A gap in the middle is taken before the free end; a full stack takes nothing.
  TEST_CHECK(findFreeY({{0, 100}, {210, 100}}, 90, top) == 110.0F);
  TEST_CHECK(findFreeY({{0, 100}, {210, 100}}, 110, top) == std::nullopt);
  TEST_CHECK(findFreeY({{300, 100}}, 90, bottom) == 200.0F);
  TEST_CHECK(findFreeY({{300, 100}, {10, 280}}, 50, bottom) == std::nullopt);

  // A toast that only fits thanks to the rounding slack still starts inside the area.
  TEST_CHECK(findFreeY({}, 400.3F, bottom) == 0.0F);
  TEST_CHECK(collapse({{{0, 400.3F}}}, bottom, false) == (std::vector<std::optional<float>>{0}));

  TEST_CHECK(!overlaps({0, 100}, {110, 50}, 10) && overlaps({0, 100}, {105, 50}, 10));
  TEST_CHECK(shiftToBottom({{100, 100}, {210, 100}}, bottom) == 90.0F);

  // Closing the middle toast moves the last one up, unless the pointer holds it.
  TEST_CHECK(collapse({{{0, 100}}, {{220, 100}}}, top, false) == (std::vector<std::optional<float>>{0, 110}));
  TEST_CHECK(collapse({{{0, 100}}, {{220, 100}, true}}, top, false) == (std::vector<std::optional<float>>{0, 220}));
  TEST_CHECK(collapse({{{300, 100}}, {{80, 100}}}, bottom, false) == (std::vector<std::optional<float>>{300, 190}));
  // Newest on edge: older toasts go around a pinned one, and off the end when there is no room.
  TEST_CHECK(
      collapse({{{0, 150}}, {{110, 100}, true}, {{0, 100}}}, top, true)
      == (std::vector<std::optional<float>>{220, 110, 0})
  );
  TEST_CHECK(collapse({{{0, 350}}, {{0, 100}}}, top, true) == (std::vector<std::optional<float>>{std::nullopt, 0}));

  // Cards taller than their slot push the next one along on this surface only.
  const std::vector<Card> cards{{{0, 100}, 104}, {{110, 100}, 100}};
  TEST_CHECK(surfaceY(cards, 1, top, 400) == 114.0F);
  const std::vector<Card> raised{{{300, 100}, 104}, {{190, 100}, 100}};
  TEST_CHECK(surfaceY(raised, 1, bottom, 300) == 86.0F);
  return 0;
}
