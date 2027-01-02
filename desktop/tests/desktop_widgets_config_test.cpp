#include "calendar_accounts_test.h"
#include "config/config_compare.h"
#include "config/config_service.h"
#include "config/plugin_widget_settings.h"
#include "config/schema/config_schema.h"
#include "scripting/plugin_i18n.h"
#include "scripting/plugin_manifest.h"
#include "shell/bar/widget_reorder.h"
#include "shell/desktop/desktop_widget_settings_registry.h"
#include "test_check.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>

namespace {
  using ipc_test::readFile;
  using ipc_test::writeFile;

  const std::string kLayout = R"(
[desktop_widgets.profile.default]
widget_order = ["unplugged", "desk"]
[desktop_widgets.profile.default.canvas."Acme Inc. Studio 12345"]
width = 3840
height = 2160
[desktop_widgets.profile.default.widget.unplugged]
type = "test/missing:counter"
output = "Acme Inc. Studio 12345"
anchor = "top_right"
offset_x = 1380.25
offset_y = -7.5
settings.counter = 42
settings.names = ["first", "second"]
settings.font = { title = "Inter", body = "Sans" }
[desktop_widgets.profile.default.widget.desk]
type = "clock"
output = "DP-1"
anchor = "bottom_left"
offset_x = 60.25
flip_y = true
settings.font = { family = "Inter", italic = true }
[desktop_widgets.profile.work.widget.desk]
type = "clock"
output = "DP-2"
offset_y = 100
)";

  void checkPluginSections(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir / "translations");
    writeFile(dir / "translations/en.json", R"({"timing":"Refresh timing"})");
    const auto path = dir / "plugin.toml";
    const std::string manifest = R"(
id = "test/counter"
name = "Counter"
version = "1.0.0"
plugin_api = 1
[[desktop_widget]]
id = "counter"
entry = "counter.luau"
[[desktop_widget.setting]]
key = "enable_scroll"
type = "bool"
label_key = "scroll"
section = "behavior"
[[desktop_widget.setting]]
key = "interval"
type = "int"
default = 5
label_key = "interval"
section = "timing"
[[desktop_widget.setting]]
key = "title"
type = "string"
label_key = "title"
)";
    writeFile(path, manifest);
    std::string error;
    const auto parsed = scripting::parsePluginManifest(path, &error);
    TEST_CHECK(parsed && parsed->entries.size() == 1);
    const auto& fields = parsed->entries.front().settings;
    TEST_CHECK(fields.size() == 3 && fields.back().section == "content");
    scripting::PluginTranslationCatalog translations;
    translations.load(dir);
    const auto specs = settings::manifestSettingSpecs(fields, &translations);
    TEST_CHECK(specs.at(0).group == "behavior");
    TEST_CHECK(specs.at(1).group == "plugin:timing" && specs.at(1).literalGroup == "Refresh timing");
    TEST_CHECK(specs.at(2).group == "content");
    for (const auto* invalid : {"''", "42"}) {
      writeFile(path, manifest + "section = " + invalid);
      TEST_CHECK(!scripting::parsePluginManifest(path, &error) && error.contains("section"));
    }
  }

  void checkSettings() {
    using namespace desktop_settings;
    DesktopWidgetState widget;
    widget.type = "clock";
    widget.settings["custom"] = std::string("kept");
    setDesktopWidgetSetting(widget, nullptr, "background_radius", 20.0);
    TEST_CHECK(desktopWidgetSettingsChanged(widget, nullptr));
    setDesktopWidgetSetting(widget, nullptr, "background_radius", 12.0);
    TEST_CHECK(!desktopWidgetSettingsChanged(widget, nullptr) && !widget.settings.contains("background_radius"));
    // Older layouts can store every default.
    for (const auto& field : desktopWidgetSettingSchema(widget.type)) {
      widget.settings[field.key] = field.defaultValue;
    }
    TEST_CHECK(!desktopWidgetSettingsChanged(widget, nullptr));
    resetDesktopWidgetSettings(widget, nullptr);
    TEST_CHECK(widget.settings.size() == 1 && widget.settings.contains("custom"));

    auto file = widget;
    file.settings["background_radius"] = std::int64_t{4};
    widget = file;
    setDesktopWidgetSetting(widget, &file, "background_radius", std::int64_t{12});
    TEST_CHECK(widget.settings.contains("background_radius") && desktopWidgetSettingsChanged(widget, &file));
    setDesktopWidgetSetting(widget, &file, "format", std::string("%S"));
    resetDesktopWidgetSettings(widget, &file);
    TEST_CHECK(widget == file && !desktopWidgetSettingsChanged(widget, &file));
  }

  void checkRecovery(const std::filesystem::path& file) {
    ConfigService config;
    const auto original = config.config().desktopWidgets;
    auto broken = kLayout;
    broken.replace(broken.find("3840"), 4, "0");
    writeFile(file, broken + R"(
anchor = "auto"
settings.timezone = "Invalid/Timezone"
[desktop_widgets.profile.work.widget.new]
output = "DP-3"
[desktop_widgets.profile.default.widget.bad]
output = ""
)");
    config.forceReload();
    const auto& recovered = config.config().desktopWidgets;
    TEST_CHECK(recovered.profile() == original.profile());
    const auto& work = recovered.profiles.at("work").widgets;
    TEST_CHECK(work.size() == 2);
    TEST_CHECK(work[0] == original.profiles.at("work").widgets[0]);
    TEST_CHECK(work[1].outputName == "DP-3");
    writeFile(file, kLayout);
  }

  void checkProfiles(const std::filesystem::path& file, const std::filesystem::path& overrides) {
    ConfigService config;
    const auto original = config.config().desktopWidgets;
    TEST_CHECK(original.widgets().size() == 2);
    TEST_CHECK(original.widgets()[0].id == "unplugged");
    const auto& plugin = original.widgets()[0].settings;
    TEST_CHECK(std::get<WidgetSettingStringMap>(plugin.at("font")).at("title") == "Inter");
    TEST_CHECK(std::get<std::vector<std::string>>(plugin.at("names")).at(1) == "second");
    auto draft = original;
    draft.widgets()[0].settings["counter"] = 42.0;
    TEST_CHECK(pollen::desktop::config::desktopWidgetLayoutsEqual(original, draft));
    TEST_CHECK(config.setDesktopWidgetsState(original, draft));
    TEST_CHECK(!std::filesystem::exists(overrides));

    draft = original;
    const auto& output = original.widgets()[0].outputName;
    TEST_CHECK(original.profile().canvases.at(output).width == 3840);
    draft.profile().canvases.at(output).width = 2560;
    draft.profile().canvases["DP-1"] = {1920, 1080};
    TEST_CHECK(config.setDesktopWidgetsState(original, draft));
    TEST_CHECK(config.config().desktopWidgets == draft);
    const auto saved = toml::parse_file(overrides.string());
    const auto changes = saved["desktop_widgets"]["profile"]["default"];
    TEST_CHECK(!changes["widget"]);
    TEST_CHECK(!changes["canvas"][output]["height"]);
    TEST_CHECK(changes["canvas"][output]["width"].value<int>() == 2560);
    TEST_CHECK(config.setDesktopWidgetsState(draft, original));
    TEST_CHECK(!config.hasOverride({"desktop_widgets"}));

    draft = original;
    draft.profiles.emplace("copy", original.profile());
    draft.profiles.try_emplace("empty");
    draft.activeProfile = "copy";
    std::ranges::reverse(draft.widgets());
    TEST_CHECK(config.setDesktopWidgetsState(original, draft));
    TEST_CHECK(config.config().desktopWidgets == draft);
    TEST_CHECK(config.desktopWidgetsBase() == original);
    const auto bytes = readFile(overrides);
    ConfigService reopened;
    reopened.forceReload();
    TEST_CHECK(reopened.config().desktopWidgets == draft);
    TEST_CHECK(reopened.setDesktopWidgetsState(draft, draft));
    TEST_CHECK(readFile(overrides) == bytes);

    auto invalid = draft;
    invalid.profiles.erase("work");
    TEST_CHECK(!reopened.setDesktopWidgetsState(draft, invalid));
    invalid = draft;
    invalid.profiles.at("default").widgets.pop_back();
    TEST_CHECK(!reopened.setDesktopWidgetsState(draft, invalid));
    invalid = draft;
    invalid.profile().canvases.at(output).height = 0;
    TEST_CHECK(!reopened.setDesktopWidgetsState(draft, invalid));
    invalid = draft;
    invalid.widgets()[0].boxWidth = -1;
    TEST_CHECK(!reopened.setDesktopWidgetsState(draft, invalid));
    TEST_CHECK(reopened.lastMutationError().contains("box_width"));
    TEST_CHECK(readFile(overrides) == bytes);

    auto renamed = draft;
    auto copy = renamed.profiles.extract("copy");
    copy.key() = "Home desk";
    renamed.profiles.insert(std::move(copy));
    renamed.activeProfile = "Home desk";
    renamed.widgets().erase(renamed.widgets().begin());
    TEST_CHECK(reopened.setDesktopWidgetsState(draft, renamed));
    TEST_CHECK(reopened.config().desktopWidgets == renamed);
    TEST_CHECK(reopened.setDesktopWidgetsState(renamed, original));
    TEST_CHECK(!reopened.hasOverride({"desktop_widgets"}));

    auto withNew = original;
    auto& added = withNew.widgets().emplace_back();
    added.id = "extra";
    added.outputName = "DP-1";
    TEST_CHECK(reopened.setDesktopWidgetsState(original, withNew));
    writeFile(file, kLayout + "\n[desktop_widgets.profile.default.widget.later]\noutput = \"DP-3\"\n");
    reopened.forceReload();
    TEST_CHECK(reopened.config().desktopWidgets.widgets().back().id == "later");
    writeFile(file, kLayout);
    reopened.forceReload();
    TEST_CHECK(reopened.setDesktopWidgetsState(withNew, original));
    TEST_CHECK(!reopened.hasOverride({"desktop_widgets"}));
  }

  void checkCombinedSave(const std::filesystem::path& overrides, bool failFirst) {
    ConfigService config;
    using Lane = std::vector<std::string>;
    const Lane moved{"workspaces", "launcher"};
    TEST_CHECK(config.setOverride({"bar", "default", "start"}, Lane{"launcher", "workspaces"}));
    const auto original = config.config().desktopWidgets;
    const auto home = config.config().controlCenter;
    HomeLayoutEdits edits{home, home};
    edits.draft.homeLeft.clear();
    edits.draft.homeRight = {"spacer", "test/missing:card", "spacer", "clock"};
    auto draft = original;
    draft.widgets()[1].offsetX += 42;
    TEST_CHECK(pollen::desktop::bar::moveWidget(config, config.config().bars.front(), {{0, 0}, {0, 2}}));
    if (failFirst) {
      const auto blocker = overrides.string() + ".tmp";
      std::filesystem::create_directory(blocker);
      TEST_CHECK(!config.setDesktopWidgetsState(original, draft, &edits));
      ConfigService failed;
      TEST_CHECK(failed.config().bars.front().startWidgets == Lane{"launcher", "workspaces"});
      TEST_CHECK(config.barPreview().bars.front().startWidgets == moved);
      TEST_CHECK(failed.config().desktopWidgets == original);
      TEST_CHECK(failed.config().controlCenter == home);
      std::filesystem::remove(blocker);
    }
    TEST_CHECK(config.setDesktopWidgetsState(original, draft, &edits));
    ConfigService reopened;
    TEST_CHECK(reopened.config().bars.front().startWidgets == moved);
    TEST_CHECK(reopened.config().desktopWidgets == draft);
    TEST_CHECK(reopened.config().controlCenter == edits.draft);
    std::swap(edits.original, edits.draft);
    TEST_CHECK(reopened.setDesktopWidgetsState(draft, original, &edits));
    TEST_CHECK(!reopened.hasOverride({"control_center"}));
    TEST_CHECK(reopened.clearOverride({"bar", "default", "start"}));
  }
  void checkSave(const std::filesystem::path& file, const std::filesystem::path& overrides) {
    {
      ConfigService session;
      const auto& original = session.config().desktopWidgets;
      auto draft = original;
      draft.widgets().front().offsetX += 20;
      const auto& home = session.config().controlCenter;
      HomeLayoutEdits edits{home, home};
      edits.draft.homeRight.clear();
      const auto bytes = readFile(overrides);
      const auto external = bytes + "\n[control_center]\nhome_left = []\n";
      writeFile(overrides, external);
      TEST_CHECK(!session.setDesktopWidgetsState(original, draft, &edits));
      TEST_CHECK(readFile(overrides) == external);
      writeFile(overrides, bytes + "\n[control_center]\nshow_tile_labels = false\n");
      TEST_CHECK(session.setDesktopWidgetsState(original, original, &edits));
      TEST_CHECK(session.config().controlCenter.homeRight.empty());
      TEST_CHECK(!session.config().controlCenter.showTileLabels);
      TEST_CHECK(!session.hasOverride({"control_center", "home_left"}));
      writeFile(overrides, bytes);
    }
    checkCombinedSave(overrides, false);
    checkCombinedSave(overrides, true);
    ConfigService config;
    const auto original = config.config().desktopWidgets;
    auto edited = original;
    auto& desk = edited.widgets()[1];
    desk.flipY = false;
    desk.offsetX = 0;
    desk.settings["font.italic"] = false;
    desk.enabled = false;
    writeFile(overrides, "[theme]\nmode = \"dark\"\n[desktop_widgets]\nenabled = false\n");
    TEST_CHECK(config.setDesktopWidgetsState(original, edited));
    const auto saved = toml::parse_file(overrides.string());
    TEST_CHECK(saved["theme"]["mode"].value<std::string>() == "dark");
    TEST_CHECK(!config.config().desktopWidgets.enabled);
    const auto profile = saved["desktop_widgets"]["profile"]["default"];
    TEST_CHECK(!profile["widget_order"]);
    TEST_CHECK(!profile["widget"]["unplugged"]);
    TEST_CHECK(!profile["widget"]["desk"]["settings"]["font"]["family"]);
    TEST_CHECK(!profile["widget"]["desk"]["output"]);
    ConfigService reopened;
    TEST_CHECK(reopened.config().desktopWidgets.widgets() == edited.widgets());
    TEST_CHECK(reopened.desktopWidgetsBase() == original);
    TEST_CHECK(reopened.setDesktopWidgetsState(edited, original));
    TEST_CHECK(!reopened.hasOverride({"desktop_widgets", "profile"}));
    TEST_CHECK(reopened.config().desktopWidgets.widgets() == original.widgets());

    const auto bytes = readFile(overrides);
    writeFile(file, kLayout + "\nflip_x = true\n");
    TEST_CHECK(!reopened.setDesktopWidgetsState(original, edited));
    TEST_CHECK(!reopened.lastMutationError().empty());
    TEST_CHECK(readFile(overrides) == bytes);
    writeFile(file, kLayout);
    const auto external = bytes + "\n[desktop_widgets.grid]\ncell_size = 32\n";
    writeFile(overrides, external);
    TEST_CHECK(!reopened.setDesktopWidgetsState(original, edited));
    TEST_CHECK(reopened.setDesktopWidgetsState(original, original));
    TEST_CHECK(readFile(overrides) == external);
    writeFile(overrides, bytes);

    const auto blocker = overrides.string() + ".tmp";
    std::filesystem::create_directory(blocker);
    TEST_CHECK(!reopened.setDesktopWidgetsState(original, edited));
    TEST_CHECK(!reopened.lastMutationError().empty());
    TEST_CHECK(readFile(overrides) == bytes);
    TEST_CHECK(reopened.config().desktopWidgets.widgets() == original.widgets());
    std::filesystem::remove(blocker);
    TEST_CHECK(reopened.setDesktopWidgetsState(original, edited));
    TEST_CHECK(reopened.lastMutationError().empty());
    TEST_CHECK(reopened.config().desktopWidgets.widgets() == edited.widgets());

    const std::string binding = "desktop_widgets.profile.default.canvas.Acme Inc. Studio 12345";
    const std::string width = binding + ".width";
    TEST_CHECK(reopened.applyOverridesJson({{width, 2560}}, nullptr, false));
    TEST_CHECK(reopened.config().desktopWidgets.profile().canvases.at(original.widgets()[0].outputName).width == 2560);
    TEST_CHECK(reopened.applyOverridesJson(nullptr, nlohmann::json::array({binding}), false));
    TEST_CHECK(reopened.config().desktopWidgets.profile().canvases == original.profile().canvases);
    const std::string path = "desktop_widgets.profile.default.widget.desk.anchor";
    TEST_CHECK(!reopened.applyOverridesJson({{path, "auto"}}, nullptr, false));
    TEST_CHECK(reopened.applyOverridesJson({{path, "top_center"}}, nullptr, false));
    TEST_CHECK(reopened.config().desktopWidgets.widgets()[1].anchor == DesktopWidgetAnchor::TopCenter);
    TEST_CHECK(reopened.applyOverridesJson(nullptr, nlohmann::json::array({path}), false));
    TEST_CHECK(reopened.config().desktopWidgets.widgets()[1].anchor == DesktopWidgetAnchor::BottomLeft);
    const std::string empty = "desktop_widgets.profile.empty";
    TEST_CHECK(reopened.applyOverridesJson({{empty + ".widget_order", nlohmann::json::array()}}, nullptr, false));
    TEST_CHECK(reopened.applyOverridesJson(nullptr, nlohmann::json::array({empty + ".widget_order"}), false));
    TEST_CHECK(reopened.config().desktopWidgets.profiles.contains("empty"));
  }
} // namespace

void checkDesktopWidgetsConfig(const std::filesystem::path& configHome, const std::filesystem::path& overridesPath) {
  using pollen::desktop::config::schema::isKnownConfigPath;
  TEST_CHECK(isKnownConfigPath({"desktop_widgets", "active_profile"}));
  TEST_CHECK(isKnownConfigPath({"desktop_widgets", "profile", "work", "canvas", "Acme Inc. Studio", "width"}));
  TEST_CHECK(!isKnownConfigPath({"desktop_widgets", "profile", "work", "canvas", "DP-1", "scale"}));
  TEST_CHECK(isKnownConfigPath({"desktop_widgets", "profile", "work", "widget_order"}));
  TEST_CHECK(isKnownConfigPath({"desktop_widgets", "profile", "work", "widget", "desk", "offset_x"}));
  TEST_CHECK(isKnownConfigPath({"desktop_widgets", "profile", "work", "widget", "desk", "settings", "font", "italic"}));
  TEST_CHECK(!isKnownConfigPath({"desktop_widgets", "widget", "desk", "output"}));
  TEST_CHECK(!isKnownConfigPath({"desktop_widgets", "profile", "work", "widget", "desk", "cx"}));
  TEST_CHECK(!isKnownConfigPath({"desktop_widgets", "profile", "work", "widget", "desk", "id"}));
  TEST_CHECK(!isKnownConfigPath({"desktop_widgets", "profile", "a.b", "widget_order"}));

  checkPluginSections(configHome / "counter");
  checkSettings();
  const auto file = configHome / "pollen" / "widgets.toml";
  TEST_CHECK(!std::filesystem::exists(overridesPath));
  writeFile(file, kLayout);
  checkRecovery(file);
  checkProfiles(file, overridesPath);
  checkSave(file, overridesPath);
  std::filesystem::remove(file);
  std::filesystem::remove(overridesPath);
}
