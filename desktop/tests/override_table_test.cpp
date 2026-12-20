#include "config/override_table.h"
#include "test_check.h"

#include <string>
#include <vector>

namespace {

  void testInsertFindErase() {
    using namespace pollen::desktop::config;
    toml::table root;
    auto& bar = *root.insert_or_assign("bar", toml::table{}).first->second.as_table();
    auto& main = *bar.insert_or_assign("main", toml::table{}).first->second.as_table();
    insertOverrideValue(main, "height", ConfigOverrideValue{std::int64_t{32}});
    insertOverrideValue(main, "start", ConfigOverrideValue{std::vector<std::string>{"clock", "tray"}});

    const std::vector<std::string> heightPath{"bar", "main", "height"};
    const std::vector<std::string> startPath{"bar", "main", "start"};
    TEST_CHECK(overridePathKey(heightPath) == "bar.main.height");
    TEST_CHECK(findOverrideNode(root, heightPath) != nullptr);
    TEST_CHECK(findOverrideNode(root, heightPath)->value<std::int64_t>() == 32);
    const auto* start = findOverrideNode(root, startPath);
    TEST_CHECK(start != nullptr && start->is_array() && start->as_array()->size() == 2);
    TEST_CHECK(findOverrideNode(root, {"bar", "missing", "height"}) == nullptr);

    // Erasing one leaf keeps the populated parent.
    TEST_CHECK(eraseOverridePath(root, heightPath));
    TEST_CHECK(findOverrideNode(root, heightPath) == nullptr);
    TEST_CHECK(root.get_as<toml::table>("bar") != nullptr);

    // Erasing the last leaf prunes now-empty parents, unless preserved.
    TEST_CHECK(eraseOverridePath(root, startPath, 1));
    TEST_CHECK(root.get_as<toml::table>("bar") != nullptr);
    TEST_CHECK(root.get_as<toml::table>("bar")->empty());

    TEST_CHECK(!eraseOverridePath(root, startPath));
    TEST_CHECK(!eraseOverridePath(root, {}));
  }

  void testPruneWithoutPreserve() {
    using namespace pollen::desktop::config;
    toml::table root;
    auto& theme = *root.insert_or_assign("theme", toml::table{}).first->second.as_table();
    insertOverrideValue(theme, "mode", ConfigOverrideValue{std::string{"dark"}});
    TEST_CHECK(eraseOverridePath(root, {"theme", "mode"}));
    TEST_CHECK(root.empty());
  }

} // namespace

int main() {
  testInsertFindErase();
  testPruneWithoutPreserve();
  return 0;
}
