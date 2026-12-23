#include "render/scene/input_area.h"
#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/controls/glyph_picker.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/virtual_grid_view.h"

#include <xkbcommon/xkbcommon-keysyms.h>

int main() {
  UiTestRenderer renderer;
  std::size_t categories = 0;
  GlyphPicker picker({
      .search = "Search",
      .allCategories = "All",
      .category = [&](std::string_view id) {
        ++categories;
        TEST_CHECK(!id.contains(' '));
        return std::string(id);
      },
  });
  TEST_CHECK(categories > 1);
  const auto layout = [&] {
    picker.setSize(500, 400);
    picker.layout(renderer);
  };
  auto& filters = *picker.children().at(0);
  auto& search = dynamic_cast<Input&>(*filters.children().at(0));
  auto& category = dynamic_cast<Select&>(*filters.children().at(1));
  auto& grid = dynamic_cast<VirtualGridView&>(*picker.children().at(1));
  std::string changed = "unset";
  int changes = 0;
  picker.setOnGlyphChanged([&](const std::string& glyph) {
    changed = glyph;
    ++changes;
  });

  // The current glyph is selected and scrolled into view.
  picker.setGlyph("heart");
  layout();
  TEST_CHECK(picker.glyph() == "heart" && changed == "heart");
  TEST_CHECK(grid.scrollView().scrollOffset() > 0);
  // Code points and unknown names are not listed.
  picker.setGlyph("U+F123");
  TEST_CHECK(picker.glyph().empty() && changed.empty());

  // A filter keeps the glyph while it is listed, and drops it once.
  picker.setGlyph("heart");
  changes = 0;
  const auto filter = [&](std::string_view query) {
    search.setValue("");
    search.inputArea()->dispatchFocusGain();
    for (const char c : query) {
      search.inputArea()->dispatchKey(static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(c), 0, true);
    }
    layout();
  };
  filter("HEART");
  TEST_CHECK(picker.glyph() == "heart" && changes == 0);
  filter("folder");
  TEST_CHECK(picker.glyph().empty() && changed.empty() && changes == 1);

  // Down in the search field starts at the first match; the arrow keys move from there.
  const auto press = [&](InputArea& area, std::uint32_t sym) {
    area.dispatchKey(sym, 0, 0, true);
    layout();
  };
  press(*search.inputArea(), XKB_KEY_Down);
  TEST_CHECK(grid.selectedIndex() == 0U && changed.contains("folder"));
  press(*grid.focusArea(), XKB_KEY_Left);
  TEST_CHECK(grid.selectedIndex() == 0U);
  press(*grid.focusArea(), XKB_KEY_Right);
  TEST_CHECK(grid.selectedIndex() == 1U);
  press(*search.inputArea(), XKB_KEY_Down);
  TEST_CHECK(grid.selectedIndex() == 1U + grid.layoutColumnCount());
  press(*search.inputArea(), XKB_KEY_Up);
  TEST_CHECK(grid.selectedIndex() == 1U);

  // Nothing matches: the keys do nothing.
  filter("no such glyph");
  press(*search.inputArea(), XKB_KEY_Down);
  TEST_CHECK(picker.glyph().empty());

  filter("");
  category.setSelectedIndex(1);
  picker.setGlyph("heart");
  TEST_CHECK(category.selectedIndex() == 1U);
}
