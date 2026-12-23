#include "shell/launcher/launcher_categories.h"
#include "test_check.h"

#include <string>
#include <vector>

namespace {

  using View = LauncherCategories::View;

  std::vector<View> views(const LauncherCategories& categories) {
    std::vector<View> out;
    for (const auto& slot : categories.slots()) {
      out.push_back(slot.view);
    }
    return out;
  }

} // namespace

int main() {
  const std::vector<LauncherCategory> two{{"Games", "a"}, {"Office", "b"}};
  const std::vector<LauncherCategory> three{{"Audio", "c"}, {"Games", "a"}, {"Office", "b"}};

  LauncherCategories tabs;
  tabs.setLayout(LauncherCategories::Layout::Tabs);
  TEST_CHECK(tabs.update(two, true, true, View::Pinned));
  TEST_CHECK(!tabs.update(two, true, true, View::Pinned));
  // The default view leads, the others keep their order.
  TEST_CHECK(views(tabs) == (std::vector{View::Pinned, View::RecentlyUsed, View::All, View::Category}));
  tabs.selectDefault(View::Pinned);
  TEST_CHECK(tabs.selection().slot == 0);
  tabs.selectCategory(1);
  tabs.selectSlot(2);
  tabs.selectSlot(3);
  TEST_CHECK(tabs.selection().category == "Office");
  // A pinned view that disappears falls back to everything.
  tabs.selectSlot(0);
  TEST_CHECK(tabs.update(two, true, false, View::Pinned));
  TEST_CHECK(tabs.selection().view == View::All && tabs.selection().slot == 1);

  LauncherCategories sidebar;
  sidebar.setLayout(LauncherCategories::Layout::Sidebar);
  TEST_CHECK(sidebar.update(two, false, true, View::Pinned));
  sidebar.selectSlot(3);
  TEST_CHECK(sidebar.selection().category == "Office");
  // The selection follows its category when others appear before it.
  TEST_CHECK(sidebar.update(three, true, true, View::Pinned));
  TEST_CHECK(sidebar.selection().category == "Office" && sidebar.selection().slot == 5);

  std::vector<LauncherResult> results(3);
  results[0].category = "Office";
  results[1].category = "Games";
  results[2].category = "Office";
  const std::vector<std::string> noPins;
  TEST_CHECK(sidebar.filter(results, {.pinned = noPins}).size() == 2);
  TEST_CHECK(sidebar.filter(results, {.pinned = noPins, .searching = true}).size() == 3);

  // A provider's own category applies until another provider answers.
  TEST_CHECK(sidebar.updateProvider(two, true));
  sidebar.selectProviderOption(1);
  TEST_CHECK(sidebar.filter(results, {.pinned = noPins, .singleProvider = true}).size() == 1);
  TEST_CHECK(!sidebar.updateProvider(two, false) && sidebar.activeProviderOption() == 1);
  TEST_CHECK(sidebar.updateProvider(two, true) && sidebar.activeProviderOption() == 0);

  LauncherCategories strip;
  TEST_CHECK(!strip.update({}, false, true, View::All));
  TEST_CHECK(strip.slots().empty());
}
