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

  void testDesktopWidgetEdits() {
    using namespace pollen::desktop::config;
    DesktopWidgetsConfig base;
    auto& clock = base.widgets().emplace_back();
    clock.id = "desk";
    clock.outputName = "Acme Panel 12345";
    clock.offsetX = 1000;
    clock.flipX = true;
    clock.settings["font.italic"] = true;
    clock.settings["background_radius"] = std::int64_t{12};
    auto original = base;
    original.widgets()[0].offsetY = 12;
    auto overrides = toml::parse(R"(
      [desktop_widgets]
      enabled = false
      [desktop_widgets.profile.default.widget.desk]
      offset_y = 12
      [theme]
      mode = "dark"
    )");
    auto draft = original;
    auto& edited = draft.widgets()[0];
    edited.offsetX = 0;
    edited.flipX = false;
    edited.settings["font.italic"] = false;
    edited.settings["background_radius"] = 12.0;
    applyDesktopWidgetEdits(overrides, base, original, draft);
    const auto entry = overrides["desktop_widgets"]["profile"]["default"]["widget"]["desk"];
    TEST_CHECK(entry["offset_x"].value<double>() == 0.0);
    TEST_CHECK(entry["offset_y"].is_integer());
    TEST_CHECK(entry["flip_x"].value<bool>() == false);
    TEST_CHECK(entry["settings"]["font"]["italic"].value<bool>() == false);
    TEST_CHECK(!entry["settings"]["background_radius"]);
    TEST_CHECK(!entry["output"]);
    TEST_CHECK(!overrides["desktop_widgets"]["profile"]["default"]["widget_order"]);
    applyDesktopWidgetEdits(overrides, base, draft, base);
    TEST_CHECK(!overrides["desktop_widgets"]["profile"]);
    TEST_CHECK(overrides["desktop_widgets"]["enabled"].value<bool>() == false);
    TEST_CHECK(overrides["theme"]["mode"].value<std::string>() == "dark");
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
  testDesktopWidgetEdits();
  testPruneWithoutPreserve();
  return 0;
}
