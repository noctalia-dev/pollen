#include "actions.h"
#include "core/application_identity.h"
#include "core/files/resource_paths.h"
#include "i18n/i18n.h"
#include "model/model.h"
#include "model/setting_options.h"
#include "pollen-desktop-ipc/network.h"
#include "pollen-desktop-ipc/recording.h"
#include "pollen-desktop-ipc/widget_link.h"
#include "render/text/glyph_registry.h"
#include "test_check.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <print>
#include <ranges>
#include <set>

using namespace pollen;

namespace {
  void widgetNavigation() {
    using desktop::ipc::WidgetLink;
    Model model;
    auto bar = Model::defaultSurface("secondary");
    const std::string scope = "desc:Desk \"left\"";
    const std::string plugin = "a_b/recorder:tile_2";
    bar.base["bar.center"] = StringList{"clock"};
    bar.overrides[scope]["bar.center"] = StringList{"group:tools"};
    bar.groups[scope].groups.push_back({.token = "group:tools", .members = {"clock_2", plugin}});
    model.loadBars(
        {Model::defaultSurface("primary"), bar},
        {{"clock_2", {.type = "clock"}}, {plugin, {.type = "a.b/recorder:tile"}}}
    );

    const auto link = WidgetLink::parse(WidgetLink{"secondary", plugin, scope}.page());
    TEST_CHECK(link && link->widget == plugin);
    TEST_CHECK(model.selectWidgetLayout(link->bar, link->widget, link->monitor) == "bar.center");
    TEST_CHECK(model.selectedBar() == 1 && model.monitorScope() == scope);
    TEST_CHECK(model.widgetType(link->widget) == "a.b/recorder:tile");
    model.selectWidget(plugin);
    TEST_CHECK(model.canSelectWidgetScope(scope) && !model.canSelectWidgetScope(""));
    TEST_CHECK(model.selectWidgetLayout("secondary", "clock", scope).empty());
    TEST_CHECK(model.selectWidgetLayout("secondary", "clock_2", {}) == "bar.center");
    TEST_CHECK(model.monitorScope() == scope);
    TEST_CHECK(model.selectWidgetLayout("secondary", "clock", {}) == "bar.center");
    TEST_CHECK(model.monitorScope().empty());
    TEST_CHECK(model.selectWidgetLayout("primary", plugin, {}).empty());
    TEST_CHECK(model.selectWidgetLayout("secondary", "group:tools", scope).empty());
    TEST_CHECK(!WidgetLink::parse("bars:[1,2,3]"));
    TEST_CHECK(!WidgetLink::parse("bars:["));
    using desktop::ipc::PluginLink;
    TEST_CHECK(PluginLink::parse(PluginLink{"a.b/recorder"}.page())->id == "a.b/recorder");
    TEST_CHECK(!PluginLink::parse("plugins") && !PluginLink::parse("plugins:recorder"));
  }

  void widgetOverrides() {
    Model model;
    model.setMonitors({{.name = "DP-1"}, {.name = "DP-2"}});
    Setting enabled("widget.clock.enabled", "widget", "essential", Owner::Shell, Control::Toggle, true);
    enabled.storage = Storage::Widget;
    enabled.widgetType = "clock";
    enabled.widgetKey = "enabled";
    enabled.widget = std::make_shared<WidgetField>();
    auto background = enabled;
    background.widgetKey = "background";
    background.id = "widget.clock.background";
    background.inheritsFrom = "bar.widget_background.enabled";
    background.initial = false;

    auto bar = Model::defaultSurface("work");
    bar.base["bar.center"] = StringList{"local"};
    bar.overrides["DP-1"][background.inheritsFrom] = true;
    auto& file = bar.widgets["DP-1"]["local"];
    file.values[enabled.id] = file.fileValues[enabled.id] = false;
    file.fileActions["left"] = "panel-toggle launcher";
    model.loadBars({bar}, {{"local", {.type = "clock"}}});
    model.widgetActions.gestures = {"left", "middle"};
    model.selectWidget("local");
    TEST_CHECK(model.setMouseAction("middle", "none"));
    TEST_CHECK(model.get(background) == Value{false});
    TEST_CHECK(model.canSelectWidgetScope("DP-2"));
    model.selectMonitorScope("DP-1");
    TEST_CHECK(model.inherited(background) && model.get(background) == Value{true});
    TEST_CHECK(!model.widgetEnabled("local") && !model.canResetWidget());
    TEST_CHECK(model.set(enabled, true) && model.widgetEnabled("local"));
    TEST_CHECK(model.set(background, false) && model.changed(background));
    TEST_CHECK(model.mouseBinding("middle").inherited == "none");
    TEST_CHECK(model.setMouseAction("left", "none"));
    TEST_CHECK(model.setMouseAction("left", "panel-toggle launcher") && model.mouseBinding("left").custom.empty());
    TEST_CHECK(model.set(enabled, false) && !model.changed(enabled));
    TEST_CHECK(model.changed(background) && model.canResetWidget());
    TEST_CHECK(model.set(background, true) && model.inherited(background) && !model.canResetWidget());
    model.selectMonitorScope("");
    TEST_CHECK(model.set(background, true) && model.changed(background));
    model.selectMonitorScope("DP-2");
    TEST_CHECK(model.get(background) == Value{true} && model.widgetEnabled("local"));
    TEST_CHECK(model.set(enabled, false) && !model.widgetEnabled("local"));
    TEST_CHECK(model.changedCount("bars") == 1 && model.resetPage("bars"));
    TEST_CHECK(model.widgetEnabled("local") && !model.canResetWidget());
    TEST_CHECK(model.setMouseAction("middle", "volume-up"));
    model.resetWidget();
    TEST_CHECK(model.mouseBinding("middle").inherited == "none" && model.mouseBinding("middle").custom.empty());
    model.removeMonitorOverride();
    TEST_CHECK(!model.surfaceProfile().widgets.contains("DP-2") && model.changed(background));
    TEST_CHECK(model.set(background, false) && !model.changed(background));
    TEST_CHECK(model.mouseBinding("middle").custom == "none");
  }

  void displayLayout() {
    Model model;
    model.setMonitors({
        {.name = "DP-1",
         .width = 3840,
         .height = 2160,
         .position = DisplayPosition{0, 0},
         .defaults = {{"output.mode", std::string("3840 × 2160")}},
         .modes = {{"3840 × 2160", "60 Hz"}, {"1920 × 1080", "60 Hz"}}},
        {.name = "DP-2", .width = 1200, .height = 800, .position = DisplayPosition{5760, 0}},
        {.name = "DP-3", .width = 1920, .height = 1080, .position = DisplayPosition{3840, 0}},
    });
    TEST_CHECK(!model.moveDisplay(1, {5760, 0}) && !model.displayDirty());
    const auto& scale = setting("output.scale");
    TEST_CHECK(scale.control == Control::Stepper && scale.step == 5 && scale.unit == "%");
    TEST_CHECK(!model.set(scale, 24) && !model.set(scale, 401) && !model.displayDirty());
    TEST_CHECK(model.set(scale, 25) && model.displayLayout()[0].width == 15360);
    TEST_CHECK(model.set(scale, 400) && model.displayLayout()[0].width == 960);
    TEST_CHECK(model.set(scale, 113) && model.displayLayout()[0].width == 3398);
    TEST_CHECK(model.set(scale, 100) && !model.displayDirty());
    TEST_CHECK(model.set(scale, 125));
    TEST_CHECK(model.set(setting("nightlight.enabled"), true));
    TEST_CHECK(model.resetPage("nightlight") && !std::get<bool>(model.get("nightlight.enabled")));
    TEST_CHECK(model.displayDirty() && model.get("output.scale") == Value{125});
    auto layout = model.displayLayout();
    TEST_CHECK(layout[0].width == 3072 && layout[0].height == 1728);
    TEST_CHECK(layout[2].position.x == 3072 && layout[1].position.x == 4992);
    TEST_CHECK(displaysConnected(layout));
    layout[1].position.y = layout[2].bottom();
    TEST_CHECK(!displaysConnected(layout));
    layout[1].position.y = 0;
    TEST_CHECK((snapDisplay(layout, layout[1], {-1180, 15}, 40) == DisplayPosition{-1200, 0}));
    TEST_CHECK((snapDisplay(layout, layout[1], {949, -800}, 40) == DisplayPosition{936, -800}));
    TEST_CHECK((snapDisplay(layout, layout[1], {390, 1750}, 40) == DisplayPosition{390, 1728}));
    TEST_CHECK((snapDisplay(layout, layout[1], {4900, 271}, 40) == DisplayPosition{4992, 280}));
    TEST_CHECK(model.set(setting("output.transform"), std::string("Mirror and rotate 90°")));
    layout = model.displayLayout();
    TEST_CHECK(layout[0].width == 1728 && layout[0].height == 3072 && layout[2].position.x == 1728);
    TEST_CHECK(model.set(setting("output.mode"), std::string("1920 × 1080")));
    TEST_CHECK(model.set(setting("output.scale"), 175));
    layout = model.displayLayout();
    TEST_CHECK(layout[0].width == 617 && layout[0].height == 1097);
    TEST_CHECK(model.set(setting("output.enabled"), false));
    TEST_CHECK(!model.moveDisplay(0, {20, 20}) && model.displayLayout().size() == 2);
    // Identify uses the connector list even when the map omits a disabled screen.
    TEST_CHECK((model.outputNames() == StringList{"DP-1", "DP-2", "DP-3"}));
    TEST_CHECK(model.displayLayout()[0].index == 1 && model.displayLayout()[1].index == 2);
    TEST_CHECK(model.moveDisplay(1, {-1200, 0}) && model.beginDisplayPreview());
    model.keepDisplays();
    TEST_CHECK(!model.displays().positions.contains(0));
    TEST_CHECK(model.set(setting("nightlight.enabled"), true));
    TEST_CHECK(model.resetPage("displays") && std::get<bool>(model.get("nightlight.enabled")));
  }

  void stateValues() {
    Model model;
    auto& state = model.state;
    const auto& gap = setting("layout.gap");
    const auto& mode = setting("layout.mode");
    const auto& sensitivity = setting("input.mouse.sensitivity");
    const auto& scroll = setting("input.mouse.natural_scroll");
    const auto& duration = setting("animation.duration_ms");

    TEST_CHECK(state.find("shell.lang"));
    TEST_CHECK(!state.load("unknown", 1, {}));
    TEST_CHECK(!state.reset("unknown"));
    TEST_CHECK(!state.set("unknown", 1));
    TEST_CHECK(state.load(gap.id, 16, 12));
    TEST_CHECK(!state.load(gap.id, 501, 2));
    TEST_CHECK(!state.load(gap.id, 20, -1));
    TEST_CHECK(model.get(gap) == Value{12} && model.changed(gap));
    TEST_CHECK(state.reset(gap.id));
    TEST_CHECK(model.get(gap) == Value{16} && !model.changed(gap));
    TEST_CHECK(model.set(gap, 8));
    TEST_CHECK(model.changed(gap) && state.find(gap.id)->overrideValue == ConfigValue{8});
    TEST_CHECK(!model.set(gap, true));
    TEST_CHECK(model.get(gap) == Value{8} && state.find(gap.id)->inherited == ConfigValue{16});

    TEST_CHECK(state.load(mode.id, std::string("dwindle"), {}));
    TEST_CHECK(model.get(mode) == Value{"Dwindle"} && !model.changed(mode));
    TEST_CHECK(!state.load(mode.id, {}, std::string("Dwindle")));
    TEST_CHECK(model.set(mode, std::string("Stacking")));
    TEST_CHECK(state.find(mode.id)->overrideValue == ConfigValue{"stacking"});
    TEST_CHECK(model.changedCount("layout") == 2);

    TEST_CHECK(state.load(sensitivity.id, -0.5, 0.1234));
    TEST_CHECK(model.get(sensitivity) == Value{12});
    TEST_CHECK(state.find(sensitivity.id)->overrideValue == ConfigValue{0.1234});
    TEST_CHECK(!state.load(sensitivity.id, 0, {}));
    TEST_CHECK(!state.load(sensitivity.id, 1.01, {}));
    TEST_CHECK(!state.load(sensitivity.id, {}, std::numeric_limits<double>::quiet_NaN()));
    TEST_CHECK(model.set(sensitivity, -30));
    TEST_CHECK(state.find(sensitivity.id)->overrideValue == ConfigValue{-0.3});
    TEST_CHECK(!model.set(sensitivity, 101));
    TEST_CHECK(!model.changed(scroll));
    TEST_CHECK(!state.load(scroll.id, 0, {}));
    TEST_CHECK(model.set(scroll, false) && model.changed(scroll));
    TEST_CHECK(state.find(scroll.id)->overrideValue == ConfigValue{false});
    const auto& cursor = setting("input.cursor.theme");
    TEST_CHECK(state.load(cursor.id, std::string("Handwritten"), std::string("Unlisted")));
    TEST_CHECK(model.get(cursor) == Value{"Unlisted"});
    TEST_CHECK(model.set(cursor, std::string("My-Theme")));
    TEST_CHECK(state.find(cursor.id)->overrideValue == ConfigValue{"My-Theme"});
    TEST_CHECK(model.set(cursor, std::string{}));
    TEST_CHECK(state.find(cursor.id)->overrideValue == ConfigValue{""});
    const auto& cursorSize = setting("input.cursor.size");
    TEST_CHECK(cursorSize.control == Control::Stepper && cursorSize.step == 1);
    TEST_CHECK(state.load(cursorSize.id, 24, 512));
    TEST_CHECK(model.get(cursorSize) == Value{512} && !model.set(cursorSize, 513));
    TEST_CHECK(model.set(cursorSize, 1) && !model.set(cursorSize, 0));
    TEST_CHECK(model.set(cursorSize, 32) && state.find(cursorSize.id)->overrideValue == ConfigValue{32});
    TEST_CHECK(model.resetPage("pointer"));
    TEST_CHECK(model.get(cursor) == Value{""} && model.get(cursorSize) == Value{32});
    TEST_CHECK(model.resetPage("appearance", {}, false));
    TEST_CHECK(model.get(cursor) == Value{""} && model.get(cursorSize) == Value{32});
    TEST_CHECK(model.resetPage("appearance"));
    TEST_CHECK(model.get(cursor) == Value{"Handwritten"} && !state.find(cursor.id)->overrideValue);
    TEST_CHECK(model.get(cursorSize) == Value{24} && !state.find(cursorSize.id)->overrideValue);
    TEST_CHECK(model.get(sensitivity) == Value{-50});
    TEST_CHECK(!state.find(scroll.id)->overrideValue && !state.find(scroll.id)->inherited);
    TEST_CHECK(model.changedCount("pointer") == 0);

    TEST_CHECK(model.set(duration, 10000));
    TEST_CHECK(!model.set(duration, 10001) && !model.set(duration, 0));
    TEST_CHECK(model.resetPage("layout"));
    TEST_CHECK(model.get(mode) == Value{"Dwindle"} && model.get(gap) == Value{16});
    TEST_CHECK(model.changedCount() == 1 && model.get(duration) == Value{10000});
    TEST_CHECK(model.resetPage("effects"));
    TEST_CHECK(model.get(duration) == Value{250} && model.changedCount() == 0);
  }

  void stateEdits() {
    Model model;
    auto& state = model.state;
    const auto& gap = setting("layout.gap");
    const auto& mode = setting("layout.mode");
    const auto& scroll = setting("input.mouse.natural_scroll");
    const auto& speed = setting("input.mouse.sensitivity");
    TEST_CHECK(state.load(gap.id, 16, 12));
    TEST_CHECK(state.load(speed.id, {}, 0.1234));
    TEST_CHECK(model.changed(gap) && !state.find(gap.id)->pending());

    int writes = 0;
    SettingsState::Edits received;
    auto write = [&](const SettingsState::Edits& edits) -> SettingsState::SaveResult {
      ++writes;
      received = edits;
      return {};
    };
    TEST_CHECK(state.save(Storage::Compositor, write) && writes == 0);
    TEST_CHECK(model.set(gap, 18) && model.set(gap, 12));
    TEST_CHECK(!state.find(gap.id)->pending());
    TEST_CHECK(model.set(scroll, true) && state.reset(scroll.id));
    TEST_CHECK(state.save(Storage::Compositor, write) && writes == 0);

    TEST_CHECK(model.resetPage("layout"));
    TEST_CHECK(!model.changed(gap) && state.find(gap.id)->pending());
    TEST_CHECK(model.set(mode, std::string("Master")));
    TEST_CHECK(model.set(scroll, false));
    TEST_CHECK(!state.load(gap.id, 18, 14));
    TEST_CHECK(state.save(Storage::Desktop, write) && writes == 0);
    state.discard(Storage::Desktop);
    const SettingsState::Edits expected{
        {gap.id, std::nullopt},
        {mode.id, std::string("master")},
        {scroll.id, false},
    };
    auto failed = state.save(Storage::Compositor, [&](const auto& edits) -> SettingsState::SaveResult {
      TEST_CHECK(edits == expected);
      return std::unexpected("write failed");
    });
    TEST_CHECK(!failed && failed.error() == "write failed");
    TEST_CHECK(state.find(gap.id)->savedOverride == ConfigValue{12});
    TEST_CHECK(model.get(gap) == Value{16} && model.get(mode) == Value{"Master"});
    TEST_CHECK(state.save(Storage::Compositor, write) && writes == 1 && received == expected);
    TEST_CHECK(state.save(Storage::Compositor, write) && writes == 1);
    TEST_CHECK(!state.find(gap.id)->savedOverride);
    TEST_CHECK(model.changed(scroll) && !state.find(scroll.id)->pending());

    TEST_CHECK(model.set(gap, 10) && model.set(speed, 80));
    TEST_CHECK(state.reset(mode.id));
    state.discard(Storage::Compositor);
    TEST_CHECK(model.get(gap) == Value{16} && model.get(mode) == Value{"Master"});
    TEST_CHECK(model.get(speed) == Value{12} && state.find(speed.id)->overrideValue == ConfigValue{0.1234});
    TEST_CHECK(state.save(Storage::Compositor, write) && writes == 1);

    const auto& retention = setting("notification.history_retention_hours");
    TEST_CHECK(state.load(retention.id, 5.0, 9.6));
    TEST_CHECK(model.set(retention, 12) && model.set(retention, 10));
    TEST_CHECK(!state.pending(Storage::Desktop) && state.find(retention.id)->overrideValue == ConfigValue{9.6});
    TEST_CHECK(model.set(speed, 24) && model.set(speed, 12));
    TEST_CHECK(!state.pending(Storage::Compositor) && state.find(speed.id)->overrideValue == ConfigValue{0.1234});

    // One control stages both edits. A failed second writer must not repeat the first save.
    const auto& motion = setting("accessibility.reduce_motion");
    TEST_CHECK(model.set(motion, true));
    TEST_CHECK(state.save(Storage::Compositor, write));
    TEST_CHECK(received == SettingsState::Edits{{"animation.enabled", false}});
    TEST_CHECK(!state.save(Storage::Desktop, [](const auto&) -> SettingsState::SaveResult {
      return std::unexpected("offline");
    }));
    TEST_CHECK(!state.pending(Storage::Compositor) && state.pending(Storage::Desktop));
    TEST_CHECK(state.save(Storage::Desktop, write));
    TEST_CHECK(received == SettingsState::Edits{{"shell.animation.enabled", false}});
    TEST_CHECK(model.resetPage("accessibility"));
    TEST_CHECK(
        model.get(motion) == Value{false} && state.pending(Storage::Compositor) && state.pending(Storage::Desktop)
    );
  }

  void undoReset() {
    Model model;
    const auto& mod = setting("general.mod_key");
    const auto& motion = setting("accessibility.reduce_motion");
    TEST_CHECK(model.state.load("input.keyboard.repeat_rate", 40, 55));
    TEST_CHECK(model.set(mod, std::string("Alt")) && model.set(motion, true));
    const auto before = model.state.overrides();
    TEST_CHECK(model.resetPage("keyboard") && model.resetPage("accessibility"));
    TEST_CHECK(model.get("input.keyboard.repeat_rate") == Value{40} && model.get(motion) == Value{false});
    model.restoreOverrides(before);
    TEST_CHECK(model.state.overrides() == before);
    TEST_CHECK(!model.state.find("input.keyboard.repeat_rate")->pending());
    TEST_CHECK(model.get("input.keyboard.repeat_rate") == Value{55} && model.get(motion) == Value{true});
    TEST_CHECK(model.get(mod) == Value{"Alt"});
  }

  // Storage is declared in the catalog. This pins it to the config-path grammar the
  // model used to read from ids, and is the only place allowed to read that grammar.
  void storageDeclarations() {
    const Model model;
    for (const auto& s : settings()) {
      TEST_CHECK(s.owner != Owner::Shell || s.usesDesktop());
      Storage expected = Storage::Local;
      if (s.id == "accessibility.reduce_motion") {
        TEST_CHECK(s.usesDesktop() && s.usesUmbriel());
        expected = Storage::Motion;
      } else if (s.control == Control::Application) {
        expected = Storage::AppDefault;
      } else if (s.usesDesktop()) {
        TEST_CHECK(s.owner == Owner::Shell && !s.usesUmbriel());
        expected = Storage::Desktop;
      }
      if (s.owner == Owner::Compositor && !s.id.contains("[]") && !s.id.starts_with("output.")) {
        expected = Storage::Compositor;
      } else if (model.collections.contains(s.page)) {
        expected = Storage::Entry;
      } else if (s.id.starts_with("output.")) {
        expected = Storage::Output;
      } else if (s.page == "bars") {
        expected = Storage::Bar;
      }
      if (s.storage != expected || s.ruleCondition != s.id.contains("[].match.")) {
        std::println(stderr, "storage mismatch: {}", s.id);
      }
      TEST_CHECK(s.storage == expected && s.ruleCondition == s.id.contains("[].match."));
    }
  }

  // Descriptions and summaries are sentences; an empty description is allowed.
  bool endsSentence(std::string_view text) {
    return text.empty() || text.ends_with('.') || text.ends_with('?') || text.ends_with('!');
  }

  // Every reference a declaration makes must point at a real setting.
  void declarationInvariants() {
    const auto exists = [](std::string_view id) { return std::ranges::contains(settings(), id, &Setting::id); };
    for (const auto& s : settings()) {
      for (const auto* conditions : {&s.visibleWhen, &s.hiddenWhen, &s.enabledWhen}) {
        for (const auto& c : *conditions) {
          TEST_CHECK(exists(c.key));
        }
      }
      for (const auto* ref : {&s.inheritsFrom, &s.pairedWith, &s.fontFamilyFrom}) {
        TEST_CHECK(ref->empty() || exists(*ref));
      }
      TEST_CHECK(s.path == PathKind::None || s.control == Control::Text);
      if (s.glyph) {
        const auto& glyph = std::get<std::string>(s.initial);
        TEST_CHECK(s.control == Control::Text && (glyph.empty() || GlyphRegistry::contains(glyph)));
        TEST_CHECK(!s.title().starts_with("!!"));
      }
    }
    for (const auto& p : pages()) {
      TEST_CHECK(p.view != PageView::Rules || collectionKind(p.id) != CollectionKind::Generic);
      TEST_CHECK(!p.summary().empty() && endsSentence(p.summary()));
    }
    for (const auto& d : domains()) {
      TEST_CHECK(!d.summary().empty() && endsSentence(d.summary()));
      // Count only the largest mutually exclusive group for each selector (e.g. palette source).
      int essentials = 0;
      std::map<std::string, std::map<Value, int>> alternatives;
      for (const auto& s : settings()) {
        if (!s.essential || s.surface() || page(s.page).domain != d.id) {
          continue;
        }
        if (s.visibleWhen.size() == 1 && s.visibleWhen.front().op == Condition::Op::Equal) {
          const auto& condition = s.visibleWhen.front();
          ++alternatives[condition.key][condition.value];
        } else {
          ++essentials;
        }
      }
      for (const auto& [key, counts] : alternatives) {
        essentials += std::ranges::max(counts | std::views::values);
      }
      TEST_CHECK(essentials <= 18);
    }
    // Per-monitor and per-item settings need the selector on their own page. Bar essentials stay on theirs.
    for (const auto& s : settings()) {
      TEST_CHECK(!s.essential || s.scalar() || s.surface() || s.storage == Storage::Motion);
    }
  }

  void choiceOptions() {
    Model m;
    const auto displays = settingOptions(m, setting("desktop_icons.output"), {});
    TEST_CHECK(displays.values.at(displays.selected).empty());
    TEST_CHECK(displays.labels.at(displays.selected) == optionLabel("Automatic"));

    const desktop::ipc::RecordingInputs inputs{{"mic.usb", "Desk microphone"}};
    const auto& microphone = setting("shell.recording.microphone_device");
    TEST_CHECK(m.set(microphone, std::string("mic.gone")));
    const auto mics = settingOptions(m, microphone, inputs);
    TEST_CHECK(mics.values.size() == mics.labels.size() && mics.values.at(mics.selected) == "mic.gone");
    TEST_CHECK(mics.labels.at(mics.selected).ends_with("mic.gone"));
    TEST_CHECK(std::ranges::contains(mics.labels, "Desk microphone"));

    const auto& container = setting("shell.recording.container");
    for (const auto& format : container.choices) {
      TEST_CHECK(m.set(container, format));
      const auto codecs = settingOptions(m, setting("shell.recording.video_codec"), inputs);
      TEST_CHECK(!codecs.values.empty() && codecs.values.size() == codecs.labels.size());
      for (const auto& codec : codecs.values) {
        TEST_CHECK(desktop::ipc::recording::supportsVideoCodec(format, codec));
      }
    }

    const auto& blur = setting("window_rule[].blur");
    m.editRule("rules", {});
    TEST_CHECK(m.set(blur, std::string("Yes")));
    TEST_CHECK(!std::ranges::contains(settingOptions(m, blur, inputs).values, "Inherit"));
  }

  // Translations that the catalog no longer declares would still reach every translator.
  void unusedTranslations() {
    std::set<std::string> used;
    for (const auto& s : settings()) {
      used.insert("schema." + i18n::keySegment(StringUtils::replaceAll(s.id, "[]", "")));
      used.insert("navigation.groups." + s.group);
    }
    for (const auto& p : pages()) {
      used.insert("navigation.sections." + p.id);
    }
    for (const auto& d : domains()) {
      used.insert("navigation.categories." + d.id);
    }
    std::ifstream file(paths::assetPath("translations/en.json"));
    const auto root = nlohmann::json::parse(file).at("settings");
    const auto check = [&](this const auto& self, const nlohmann::json& node, const std::string& path) -> void {
      if (used.contains(path)) {
        return;
      }
      if (!node.is_object()) {
        std::println(stderr, "unused translation: settings.{}", path);
      }
      TEST_CHECK(node.is_object());
      for (const auto& [key, child] : node.items()) {
        self(child, std::format("{}.{}", path, key));
      }
    };
    check(root.at("schema"), "schema");
    for (const auto* section : {"groups", "sections", "categories"}) {
      check(root.at("navigation").at(section), std::string("navigation.") + section);
    }
  }

  void networkProfiles() {
    namespace net = desktop::ipc::network;
    net::Edit edit;
    edit.original.ipv4 = edit.updated.ipv4 = {net::manual, "192.0.2.10/24", "192.0.2.1", "192.0.2.53"};
    edit.original.ipv6 = edit.updated.ipv6 = {.method = net::automatic, .addresses = "2001:db8::1/64"};
    TEST_CHECK(net::profileForSave(edit) == edit.updated);
    edit.updated.ipv4.method = net::automatic;
    auto saved = net::profileForSave(edit);
    TEST_CHECK((saved.ipv4 == net::Ip{.method = net::automatic, .dns = "192.0.2.53"}));
    // Extra addresses beside automatic ones stay visible, so they stay saved.
    TEST_CHECK(saved.ipv6 == edit.original.ipv6);
    edit.updated.ipv4.method = edit.updated.ipv6.method = net::disabled;
    saved = net::profileForSave(edit);
    TEST_CHECK((saved.ipv4 == net::Ip{.method = net::disabled} && saved.ipv6 == saved.ipv4));
    TEST_CHECK(net::parseChanges(edit.original.ipv4, saved.ipv4, false));
    TEST_CHECK(edit.updated.ipv4.addresses == "192.0.2.10/24");
  }

  void displayTargets() {
    Model model;
    const auto& follow = setting("notification.follow_focused_output");
    const auto& list = setting("notification.monitors");
    const auto displays = [&] { return std::get<StringList>(model.get(list)); };
    TEST_CHECK(model.displayTarget(follow) == DisplayTarget::All && !model.isVisible(list));
    TEST_CHECK(!model.setDisplayTarget(follow, DisplayTarget::Selected));

    model.setMonitors({{.name = "DP-1"}, {.name = "DP-2"}});
    TEST_CHECK(model.setDisplayTarget(follow, DisplayTarget::Selected));
    TEST_CHECK(model.displayTarget(follow) == DisplayTarget::Selected && model.isVisible(list));
    TEST_CHECK(displays() == StringList{"DP-1", "DP-2"});

    // Following the active display keeps the selection for later.
    TEST_CHECK(model.set(list, StringList{"DP-2"}) && model.setDisplayTarget(follow, DisplayTarget::Active));
    TEST_CHECK(model.displayTarget(follow) == DisplayTarget::Active && !model.isVisible(list));
    TEST_CHECK(model.setDisplayTarget(follow, DisplayTarget::Selected) && displays() == StringList{"DP-2"});
    TEST_CHECK(model.setDisplayTarget(follow, DisplayTarget::All) && displays().empty());
    TEST_CHECK(model.displayTarget(follow) == DisplayTarget::All);
  }

  void declaredVisibility() {
    Model m;
    TEST_CHECK(m.set(setting("input.touchpad.enabled"), false));
    TEST_CHECK(!m.isVisible(setting("input.touchpad.tap")) && page("touchpad").inlineSection());
    TEST_CHECK(!page("bars").inlineSection() && !page("displays").inlineSection());
    TEST_CHECK(m.isVisible(setting("theme.builtin")) && !m.isVisible(setting("theme.custom_palette")));
    TEST_CHECK(m.set(setting("theme.source"), std::string("Custom")));
    TEST_CHECK(!m.isVisible(setting("theme.builtin")) && m.isVisible(setting("theme.custom_palette")));
    TEST_CHECK(m.hasDependents("theme.source"));
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  loadActions(umbrielActions());
  stateValues();
  displayLayout();
  widgetNavigation();
  widgetOverrides();
  stateEdits();
  undoReset();
  storageDeclarations();
  declaredVisibility();
  displayTargets();
  declarationInvariants();
  choiceOptions();
  unusedTranslations();
  networkProfiles();
  TEST_CHECK(std::filesystem::is_regular_file(paths::assetPath("pollen.json")));
  TEST_CHECK(std::filesystem::is_regular_file(paths::assetPath("pollen-mark.svg")));
  for (const auto& language : setting("shell.lang").choices) {
    if (!language.empty()) {
      TEST_CHECK(std::filesystem::is_regular_file(paths::assetPath("translations/" + language + ".json")));
      TEST_CHECK(!i18n::Service::instance().lookup("settings.languages." + language).empty());
    }
  }
  std::set<std::string> ids;
  for (const auto& s : settings()) {
    TEST_CHECK(!s.title().empty() && !s.title().starts_with("!!"));
    TEST_CHECK(endsSentence(s.description()));
    for (auto key : s.choiceLabelKeys) {
      TEST_CHECK(!i18n::Service::instance().lookup(key).empty());
    }
    TEST_CHECK(!i18n::Service::instance().lookup("settings.navigation.groups." + s.group).empty());
    TEST_CHECK(ids.insert(s.id).second);
    TEST_CHECK(!page(s.page).title().empty());
    if (s.control == Control::Choice || s.control == Control::Segmented) {
      TEST_CHECK(!s.choices.empty());
    }
    if (s.control == Control::Application) {
      TEST_CHECK(!s.placeholder() && s.choices.empty());
      if (const auto* types = std::get_if<StringList>(&s.association)) {
        TEST_CHECK(!types->empty());
      }
    }
  }
  for (const auto& p : pages()) {
    TEST_CHECK(!p.title().empty() && !p.title().starts_with("!!"));
    TEST_CHECK(!p.summary().empty() && !p.summary().starts_with("!!"));
    TEST_CHECK(GlyphRegistry::contains(p.icon));
    TEST_CHECK(!domain(p.domain).title().empty());
  }
  for (const auto& category : domains()) {
    TEST_CHECK(!category.title().empty() && !category.title().starts_with("!!"));
    TEST_CHECK(!category.summary().empty() && !category.summary().starts_with("!!"));
    TEST_CHECK(GlyphRegistry::contains(category.icon));
    TEST_CHECK(std::filesystem::is_regular_file(paths::assetPath("banners/" + category.id + ".svg")));
    TEST_CHECK(std::ranges::any_of(pages(), [&](const Page& page) { return page.domain == category.id; }));
  }

  TEST_CHECK(!page(kRegionTimePage).inlineSection() && page(kRegionTimePage).extra == PageExtra::SystemClock);
  for (const auto* query : {"automatic time", "timezone", "NTP", "system clock"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == kRegionTimePage);
  }
  TEST_CHECK(setting("shell.time_format").page == kRegionTimePage);
  TEST_CHECK(setting("shell.date_format").page == kRegionTimePage);
  TEST_CHECK(setting("shell.lang").page == kRegionTimePage);
  TEST_CHECK(setting("location.address").page == "general");
  for (const auto* query : {"cursor theme", "cursor size"}) {
    const auto hits = search(query);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "appearance");
    TEST_CHECK(setting(hits.front().settingId).essential);
  }
  TEST_CHECK(setting("input.cursor.hide_when_typing").page == "pointer");
  TEST_CHECK(!page("sound").inlineSection());
  TEST_CHECK(page("sound").extra == PageExtra::Sound);
  for (const auto* query :
       {"PipeWire", "headphones", "EasyEffects presets", "balance", "test microphone", "test speaker", "audio devices",
        "hardware profiles", "input port", "output port"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "sound");
  }
  TEST_CHECK(page("bluetooth").inlineSection() && page("bluetooth").domain == "connections");
  for (const auto* query : {"BlueZ", "paired devices", "discoverable", "rename adapter"}) {
    const auto hits = search(query);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "bluetooth");
  }
  TEST_CHECK(page("network").inlineSection() && page("network").domain == "connections");
  for (const auto* query : {"NetworkManager", "Wi-Fi DNS", "IPv6 gateway", "saved connections", "autoconnect"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "network");
  }
  for (const auto* query : {"Bluetooth battery", "pair headphones", "captive portal"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(std::ranges::none_of(hits, [](const SearchHit& hit) {
      return page(hit.pageId).domain == "connections";
    }));
  }
  for (const auto* query : {"add calendar account", "online accounts", "CalDAV"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "online-accounts");
  }
  TEST_CHECK(setting("calendar.reminders.enabled").page == "calendar");
  TEST_CHECK(StringUtils::clockMinutes("00:00") == 0);
  TEST_CHECK(StringUtils::clockMinutes("23:59") == 1439);
  for (const auto* invalid : {"24:00", "12:60", "9:00", "09:0a", "12.15"}) {
    TEST_CHECK(!StringUtils::clockMinutes(invalid));
  }

  // Reset only touches the desktop overrides. The system account is outside the settings model.
  Model account;
  TEST_CHECK(page("profile").domain == "system" && !page("profile").inlineSection());
  for (const auto* query : {"change password", "user accounts", "profile picture", "administrator"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "profile");
  }
  TEST_CHECK(account.set(setting("shell.avatar_path"), std::string("/tmp/second.png")));
  TEST_CHECK(account.changedCount("profile") == 1);
  TEST_CHECK(account.resetPage("profile"));
  TEST_CHECK(std::get<std::string>(account.get("shell.avatar_path")).empty());
  TEST_CHECK(account.changedCount() == 0);

  Model m;
  m.setMonitors(
      {{.name = "DP-1", .width = 2560, .height = 1440},
       {.name = "eDP-1",
        .width = 1920,
        .height = 1080,
        .defaults = {{"output.mode", std::string("2400 × 1350")}, {"output.scale", 125}}}}
  );
  TEST_CHECK(std::get<std::string>(m.get("shell.lang")).empty());
  TEST_CHECK(m.set(setting("shell.lang"), std::string("en")));
  TEST_CHECK(m.resetPage(kRegionTimePage));
  TEST_CHECK(std::get<std::string>(m.get("shell.lang")).empty());
  for (const auto& [id, defaults] : defaultCollections()) {
    auto& group = m.collections.at(id);
    TEST_CHECK(group.entries.empty());
    const auto& label = setting(group.labelKey);
    TEST_CHECK(label.page == id);
    group.add();
    TEST_CHECK(m.set(label, std::string("First item")));
    const auto first = group.label(0);
    group.add();
    TEST_CHECK(m.set(label, std::string("New item")));
    TEST_CHECK(group.label(group.selected) == "New item");
    TEST_CHECK(!group.move(1));
    TEST_CHECK(group.move(-1));
    TEST_CHECK(group.label(group.selected) == "New item");
    TEST_CHECK(group.remove());
    TEST_CHECK(group.label(0) == first);
    TEST_CHECK(m.changedCount(id) == 1);
    while (group.remove()) {
    }
    TEST_CHECK(!m.set(label, std::string("Missing")));
    TEST_CHECK(m.changedCount(id) == 0);
    TEST_CHECK(m.resetPage(id));
    TEST_CHECK(group.entries == defaults.entries && group.selected == 0);
  }
  m.collections.at("rules").add();
  TEST_CHECK(!m.set(setting("window_rule[].corner_radius"), std::optional<int>(-1)));
  TEST_CHECK(m.set(setting("window_rule[].corner_radius"), std::optional<int>(0)));
  m.collections.at("rules").add();
  TEST_CHECK(!std::get<std::optional<int>>(m.get("window_rule[].corner_radius")));
  TEST_CHECK(m.changedCount("rules") == 1);
  m.resetPage("rules");
  {
    const auto& left = setting("control_center.home_left");
    const auto& right = setting("control_center.home_right");
    TEST_CHECK(!m.set(left, StringList{"tile:wifi", "tile:wifi"}));
    TEST_CHECK(!m.setHomeLayout({"volume"}, {"volume"}));
    TEST_CHECK(!m.setHomeLayout({"volume"}, {"clock", "clock"}));
    TEST_CHECK(!m.setHomeLayout({"volume"}, {""}));
    TEST_CHECK(m.get(left) == left.initial && m.get(right) == right.initial);
    TEST_CHECK(m.setHomeLayout({"spacer", "volume", "spacer"}, {"spacer", "clock"}));
    TEST_CHECK(std::get<StringList>(m.get(left)) == StringList{"spacer", "volume", "spacer"});
    TEST_CHECK(m.canAddHomeControl({"spacer", {}, {}, false, true}));
    TEST_CHECK(!m.canAddHomeControl({"volume", {}, {}, false, true}));
    TEST_CHECK(!m.canAddHomeControl({"clock", {}, {}, false, true}));
    TEST_CHECK(!m.canAddHomeControl({"media", {}, {}, false, false}));
    TEST_CHECK(m.moveHomeControl(left.id, 2, right.id, 1));
    TEST_CHECK(!m.moveHomeControl(right.id, 0, right.id, 2));
    TEST_CHECK(!m.moveHomeControl(left.id, 1, left.id, 2));
    TEST_CHECK(!m.moveHomeControl(left.id, 2, right.id, 0));
    TEST_CHECK(!m.moveHomeControl(right.id, 0, left.id, 3));
    TEST_CHECK(!m.moveHomeControl("bar.start", 0, left.id, 0));
    TEST_CHECK(!m.moveHomeControl(right.id, 0, "bar.start", 0));
    TEST_CHECK(std::get<StringList>(m.get(left)) == StringList{"spacer", "volume"});
    TEST_CHECK(std::get<StringList>(m.get(right)) == StringList{"spacer", "spacer", "clock"});
    TEST_CHECK(m.moveHomeControl(right.id, 2, right.id, 0));
    TEST_CHECK(std::get<StringList>(m.get(right)) == StringList{"clock", "spacer", "spacer"});
    TEST_CHECK(m.moveHomeControl(right.id, 0, right.id, 3));
    TEST_CHECK(std::get<StringList>(m.get(right)) == StringList{"spacer", "spacer", "clock"});
    TEST_CHECK(m.setHomeLayout({}, {"missing/plugin:control"}));
    TEST_CHECK(m.moveHomeControl(right.id, 0, left.id, 0));
    TEST_CHECK(std::get<StringList>(m.get(left)) == StringList{"missing/plugin:control"});
    TEST_CHECK(m.setHomeLayout({"media"}, {"tile:media", "missing/plugin:control"}));
    TEST_CHECK(m.setHomeLayout({}, {}));
    TEST_CHECK(std::get<StringList>(m.get(left)).empty() && std::get<StringList>(m.get(right)).empty());
    TEST_CHECK(m.resetPage("control-center") && m.get(left) == left.initial && m.get(right) == right.initial);
  }
  TEST_CHECK(!m.set(setting("plugins.enabled"), StringList{"Unknown"}));
  TEST_CHECK(!m.set(setting("wallpaper.transition"), StringList{"Fade", "Fade"}));
  TEST_CHECK(m.set(setting("plugins.enabled"), StringList{"example/timer", "example/notes"}));
  m.resetPage("plugins");
  m.selectDisplay(1);
  TEST_CHECK(m.set(setting("output.sdr_white"), 400));
  m.selectDisplay(0);
  TEST_CHECK(std::get<int>(m.get("output.sdr_white")) == 203);
  TEST_CHECK(m.beginDisplayPreview());
  m.revertDisplays();
  m.selectDisplay(1);
  TEST_CHECK(std::get<int>(m.get("output.sdr_white")) == 203);
  m.selectDisplay(0);
  for (const auto& s : settings()) {
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const auto value = std::get<int>(s.initial);
      TEST_CHECK(value >= s.minimum && value <= s.maximum && s.step > 0);
    }
  }
  TEST_CHECK(m.changedCount() == 0);
  TEST_CHECK(m.set(setting("layout.mode"), std::string("Master")));
  TEST_CHECK(std::get<std::string>(m.get("layout.mode")) == "Master");
  TEST_CHECK(m.isVisible(setting("layout.master.position")) && !m.isVisible(setting("layout.stacking.drop_zones")));
  TEST_CHECK(m.changedCount("layout") == 1);
  TEST_CHECK(!m.set(setting("layout.mode"), std::string("Bogus")));
  TEST_CHECK(!m.set(setting("layout.gap"), -1));
  m.resetPage("layout");
  TEST_CHECK(m.changedCount() == 0);
  TEST_CHECK(m.keybinds.items().empty());
  const auto allActions = matchingActions("", "All");
  TEST_CHECK(allActions.size() == actions().size());
  for (const auto& matches : {allActions, matchingActions("window", "All")}) {
    std::set<std::string_view> groups;
    std::string_view previous;
    for (const auto* action : matches) {
      if (previous != action->group) {
        TEST_CHECK(groups.insert(action->group).second);
        previous = action->group;
      }
    }
    TEST_CHECK(groups.size() > 1);
  }
  const auto close = matchingActions("CLOSE focused", "Windows");
  TEST_CHECK(std::ranges::contains(close, findAction("window-close")));
  TEST_CHECK(matchingActions("window-close", "Apps").empty());
  TEST_CHECK(matchingActions("not-an-action", "All").empty());
  TEST_CHECK(matchingActions("workspace-switch", "All").at(0)->name == "workspace-switch");
  TEST_CHECK(matchingActions("spawn", "All").at(0)->name == "spawn");
  TEST_CHECK(matchingActions("replay", "Screencasting").size() == 4);
  TEST_CHECK(matchingActions("screen recording", "Screencasting").size() == 6);
  TEST_CHECK(actionName("spawn pollen-msg recording-toggle") == "spawn pollen-msg recording-toggle");
  TEST_CHECK(actionName("spawn pollen-msg recording-toggle extra") == "spawn");
  TEST_CHECK(actionName("spawn pollen-msg recording-status") == "spawn");
  TEST_CHECK(actionLabel("spawn pollen-msg recording-toggle") == "Start or stop screen recording");
  TEST_CHECK(keybindGroup({.release = "spawn pollen-msg replay-save"}) == "Screencasting");
  TEST_CHECK(actionLabel("spawn pollen-msg screenshot-output --annotate") == "Capture a display and annotate");
  TEST_CHECK(findAction("spawn pollen-msg panel-toggle launcher")->group == "Panels");
  // Only step commands may fire repeatedly while held.
  TEST_CHECK(
      findAction("spawn pollen-msg volume-up")->repeats && findAction("spawn pollen-msg brightness-down")->repeats
  );
  TEST_CHECK(
      !findAction("spawn pollen-msg volume-mute-toggle")->repeats
      && !findAction("spawn pollen-msg media-toggle")->repeats
  );
  for (const auto& action : actions()) {
    TEST_CHECK(std::ranges::contains(allActions, &action));
    TEST_CHECK(!action.title().empty() && !action.title().starts_with("!!"));
  }
  TEST_CHECK(!Keybind{}.usesAdvancedOptions());
  TEST_CHECK(!Keybind{.repeat = false}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.allowLocked = true}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.allowInhibited = true}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.cooldownMs = 50}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.context = "resize"}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.nextSubmap = "reset"}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.action = "submap resize"}.usesAdvancedOptions());
  TEST_CHECK(Keybind{.release = "submap reset"}.usesAdvancedOptions());
  const auto overview = matchingActions("overview", "Overview");
  for (const auto* name : {"window-switcher-cycle", "window-switcher-hold"}) {
    const auto* action = findAction(name);
    TEST_CHECK(std::ranges::contains(overview, action));
    const auto reverse = action->toggle().value();
    TEST_CHECK(reverse.checked(std::string(name) + " output") == false);
    TEST_CHECK(reverse.checked(std::string(name) + " reverse current") == true);
    TEST_CHECK(!reverse.checked(std::string(name) + " workspace all"));
    TEST_CHECK(reverse.command(false, std::string(name) + " reverse current") == std::string(name) + " current");
    TEST_CHECK(reverse.checked(reverse.command(false)) == false);
    TEST_CHECK(reverse.command(true) == std::string(name) + " reverse");
    TEST_CHECK(reverse.checked(reverse.command(true)) == true);
    TEST_CHECK(!reverse.checked(std::string(name) + " invalid"));
  }
  TEST_CHECK(std::ranges::contains(overview, findAction("overview-close")));
  TEST_CHECK(std::ranges::contains(overview, findAction("window-switcher-close")));
  TEST_CHECK(!findAction("overview-close")->toggle());
  for (const auto* name : {"overview-open", "overview-toggle"}) {
    const auto* action = findAction(name);
    TEST_CHECK(std::ranges::contains(overview, action));
    const auto spread = action->toggle().value();
    TEST_CHECK(spread.checked(name) == false && spread.command(false) == name);
    TEST_CHECK(spread.command(true) == action->name + " spread");
    TEST_CHECK(spread.checked(action->name + " 'spread'") == true);
    TEST_CHECK(actionName(spread.command(true)) == name);
    TEST_CHECK(matchingActions(spread.command(true), "All").front() == action);
  }
  const auto spread = matchingActions("toggle spread", "All");
  TEST_CHECK(spread.size() == 1 && spread.front()->title() == "Toggle overview");
  TEST_CHECK(actionLabel("overview-toggle spread") == "Toggle spread overview");
  TEST_CHECK(actionLabel("overview-toggle") == "Toggle workspace overview");
  TEST_CHECK(actionLabel("overview-open") == "Open workspace overview");
  TEST_CHECK(actionLabel("overview-open spread") == "Open spread overview");
  const auto* logout = findAction("session-quit");
  TEST_CHECK(matchingActions("ask before logging out", "All").at(0) == logout);
  const auto confirm = logout->toggle().value();
  TEST_CHECK(confirm.checked("session-quit") == true && confirm.command(true) == "session-quit");
  TEST_CHECK(confirm.checked("session-quit skip-confirmation") == false);
  TEST_CHECK(confirm.command(false) == "session-quit skip-confirmation");
  TEST_CHECK(actionLabel(confirm.command(true)) == "Log out");
  TEST_CHECK(actionLabel(confirm.command(false)) == "Log out without confirmation");
  TEST_CHECK(keybindMatches({.action = "window-close", .release = confirm.command(false)}, "log out"));
  TEST_CHECK(m.keybinds.validate({.trigger = "Mod+O", .action = "overview-open other"}));
  TEST_CHECK(m.keybinds.validate({.trigger = "Mod+Q", .release = "session-quit skip-confirmation spread"}));
  TEST_CHECK(actionLabel("scratchpad-toggle Music") == "Toggle scratchpad · Music");
  TEST_CHECK(actionLabel("spawn pollen-msg media-toggle") == "Play or pause");
  TEST_CHECK(actionLabel("spawn pollen-msg volume-up") == "Raise volume");
  TEST_CHECK(actionLabel("spawn pollen-msg brightness-down") == "Decrease brightness");
  TEST_CHECK(actionLabel("spawn my-program") == "Launch my-program");
  TEST_CHECK(actionName("spawn overview-toggle spread") == "spawn");
  TEST_CHECK(canonicalTrigger("Mod+Shift+1") == canonicalTrigger("Shift+Super+1"));
  TEST_CHECK(!canonicalTrigger("Mod+"));
  TEST_CHECK(!canonicalTrigger("Mod++A"));
  TEST_CHECK(!canonicalTrigger("Ctrl+Control+A"));
  TEST_CHECK(canonicalTrigger("Mod+Shift+Space", "Shift") == canonicalTrigger("Shift+Space"));
  TEST_CHECK(canonicalTrigger("Ctrl+Mod+WheelUp", "Ctrl") == canonicalTrigger("Ctrl+WheelUp"));
  TEST_CHECK(canonicalTrigger("Mod+Alt", "Alt") == canonicalTrigger("Alt"));
  TEST_CHECK(canonicalTrigger("Mod+Super+MouseLeft", "Super") == canonicalTrigger("Super+MouseLeft"));
  TEST_CHECK(!canonicalTrigger("Mod+Mod+T"));
  TEST_CHECK(scratchpadTarget(R"(scratchpad-toggle 'Project A')") == "Project A");
  const std::string_view quoted = R"(A "quote" and \ backslash)";
  TEST_CHECK(scratchpadTarget(scratchpadCommand("scratchpad-toggle", quoted)) == quoted);
  TEST_CHECK(!scratchpadTarget("spawn scratchpad-toggle Music"));
  TEST_CHECK(m.scratchpadKeybindError({.trigger = "Ctrl+F12", .action = "scratchpad-toggle Missing"}));
  TEST_CHECK(m.scratchpadKeybindError({.trigger = "Ctrl+F12", .release = "scratchpad-toggle too many"}));
  TEST_CHECK(!canonicalTrigger("WheelDown"));
  TEST_CHECK(canonicalTrigger("Mod+WheelDown"));
  TEST_CHECK(canonicalTrigger("Mod"));
  Keybind keybind{.trigger = "Mod+Q", .action = "window-close", .release = {}, .context = {}, .nextSubmap = {}};
  TEST_CHECK(m.keybinds.save(keybind));
  TEST_CHECK(m.keybinds.validate(keybind));
  TEST_CHECK(m.keybinds.conflict("Super+Q", {}));
  TEST_CHECK(!m.keybinds.conflict("Mod+Q", {}, 0));
  TEST_CHECK(!m.keybinds.conflict("Mod+Q", "resize"));
  TEST_CHECK(!m.keybinds.conflict("Mod+W", {}));
  m.keybinds.remove(0);
  keybind.trigger = "Ctrl+Alt+F12";
  TEST_CHECK(m.keybinds.save(keybind));
  TEST_CHECK(m.keybinds.items().size() == 1);
  keybind.release = "window-close";
  keybind.action.clear();
  keybind.context = "navigation";
  keybind.nextSubmap = "reset";
  keybind.cooldownMs = 250;
  TEST_CHECK(m.keybinds.save(keybind, 0));
  TEST_CHECK(m.keybinds.items().at(0) == keybind);
  Keybind draft;
  draft.action = "submap resize";
  draft.nextSubmap = "navigation";
  TEST_CHECK(m.keybinds.submaps(draft) == StringList({"navigation", "resize"}));
  TEST_CHECK(keybindMatches(draft, "navigation"));
  draft.trigger = "Ctrl+F12";
  TEST_CHECK(!m.keybinds.validate(draft));
  draft.action = "submap reset";
  TEST_CHECK(!m.keybinds.validate(draft));
  TEST_CHECK(m.keybinds.submaps(draft) == StringList({"navigation"}));
  draft.action = "submap disable";
  TEST_CHECK(m.keybinds.validate(draft));
  draft.action = "window-close";
  draft.context = "bad]";
  TEST_CHECK(m.keybinds.validate(draft));
  draft.context.clear();
  draft.action = "spawn  ";
  TEST_CHECK(m.keybinds.validate(draft));
  m.keybinds.remove(0);
  TEST_CHECK(m.keybinds.items().empty());
  TEST_CHECK(!m.set(setting("defaults.browser"), std::string("example.desktop")));
  m.resetPage("apps");
  TEST_CHECK(m.changedCount() == 0);
  TEST_CHECK(setting("audio.sound_theme").choices.front() == "freedesktop");
  TEST_CHECK(setting("bar.font.family").control == Control::FontFamily);
  TEST_CHECK(setting("bar.font.weight").control == Control::FontWeight);
  TEST_CHECK(setting("bar.position").control == Control::Segmented);
  TEST_CHECK(setting("bar.auto_hide_mode").control == Control::Segmented);
  TEST_CHECK(setting("wallpaper.transition").control == Control::MultiSelect);
  TEST_CHECK(page("plugins").inlineSection());
  for (const auto* query : {"install plugins", "get plugins"}) {
    const auto hits = search(query, {}, false);
    TEST_CHECK(!hits.empty() && hits.front().pageId == "plugins" && hits.front().settingId.empty());
    TEST_CHECK(!std::ranges::contains(hits, "plugins.enabled", &SearchHit::settingId));
  }
  const auto homeHits = search("Home layout");
  TEST_CHECK(std::ranges::contains(homeHits, "control_center.home_left", &SearchHit::settingId));
  TEST_CHECK(!std::ranges::contains(homeHits, "control_center.home_right", &SearchHit::settingId));
  for (const auto* id : {"input.tablet.map_to_output", "input.touch.map_to_output"}) {
    TEST_CHECK(setting(id).control == Control::Choice);
    TEST_CHECK(setting(id).choices == setting("workspace[].output").choices);
  }
  TEST_CHECK(setting("theme.mode").control == Control::Segmented);
  TEST_CHECK(!m.set(setting("theme.mode"), std::string("Bogus")));
  TEST_CHECK(setting("shell.clipboard_history_max_entries").control == Control::Stepper);
  TEST_CHECK(setting("input.focus.hover_raise_delay_ms").control == Control::Stepper);
  TEST_CHECK(setting("bar.auto_hide_delay_ms").control == Control::Stepper);
  TEST_CHECK(setting("bar.margin_ends").control == Control::Length);
  TEST_CHECK(m.moveWidget("bar.start", 0, "bar.center", 1));
  TEST_CHECK(std::get<StringList>(m.get("bar.center")).back() == "launcher");
  TEST_CHECK(std::get<StringList>(m.get("bar.start")).size() == 2);
  TEST_CHECK(m.moveWidget("bar.center", 1, "bar.start", 0));
  TEST_CHECK(std::get<StringList>(m.get("bar.start")).front() == "launcher");
  {
    Model plugins;
    const auto widget = plugins.addWidget("a.b/recorder:tile");
    TEST_CHECK(!widget.contains('.') && plugins.widgetType(widget) == "a.b/recorder:tile");
    TEST_CHECK(widget == "a_b/recorder:tile");
    TEST_CHECK(plugins.addWidget("a.b/recorder:tile") == widget + "_2");
    TEST_CHECK(barWidgetSuffix(widget, "a.b/recorder:tile") == "");
    TEST_CHECK(barWidgetSuffix("a_b/recorder:tile_10", "a.b/recorder:tile") == "10");
    for (const auto* name : {"clock_1", "clock_02", "clock_2extra", "local_2"}) {
      TEST_CHECK(!barWidgetSuffix(name, "clock"));
    }
  }
  TEST_CHECK(m.addBar("secondary"));
  m.selectMonitorScope("DP-1");
  TEST_CHECK(m.monitorScope() == "DP-1" && m.surfaceProfile().overrides.empty());
  TEST_CHECK(m.inherited(setting("bar.thickness")));
  TEST_CHECK(m.set(setting("bar.thickness"), 45));
  TEST_CHECK(!m.inherited(setting("bar.thickness")));
  m.selectMonitorScope("");
  TEST_CHECK(std::get<int>(m.get("bar.thickness")) == 34);
  m.selectMonitorScope("DP-1");
  TEST_CHECK(std::get<int>(m.get("bar.thickness")) == 45);
  m.resetField(setting("bar.thickness"));
  TEST_CHECK(std::get<int>(m.get("bar.thickness")) == 34);
  m.removeMonitorOverride();
  m.deleteBar();
  {
    // A reset reveals the config file's font, not the interface font.
    const auto& font = setting("bar.font.family");
    auto profile = Model::defaultSurface("file");
    profile.base[font.id] = std::string("File Font");
    profile.fileValues[""][font.id] = std::string("File Font");
    Model bars;
    bars.loadBars({profile}, {});
    TEST_CHECK(bars.set(font, std::string("Other Font")) && bars.changed(font));
    bars.resetField(font);
    TEST_CHECK(bars.get(font) == Value{"File Font"} && !bars.changed(font));
  }
  {
    Model preview;
    preview.setMonitors({{.name = "DP-1"}, {.name = "DP-2"}});
    preview.selectMonitorScope("DP-1");
    const auto& size = setting("bar.thickness");
    TEST_CHECK(preview.inherited(size) && !preview.set(size, -1));
    TEST_CHECK(preview.set(size, preview.get(size)) && preview.resetPage("bars"));
    TEST_CHECK(!preview.barsPending() && preview.surfaceProfile().overrides.empty());
    preview.setMonitors({{.name = "DP-2"}});
    TEST_CHECK(preview.monitorScope().empty());
    preview.selectMonitorScope("DP-2");
    TEST_CHECK(preview.set(size, 52));
    preview.setMonitors({{.name = "DP-1"}});
    TEST_CHECK(preview.monitorScope() == "DP-2" && preview.get(size) == Value{52});
    preview.selectMonitorScope("");
    TEST_CHECK(preview.get(size) == size.initial);
  }
  TEST_CHECK(m.set(setting("accessibility.reduce_motion"), true));
  TEST_CHECK(!std::get<bool>(m.get("shell.animation.enabled")));
  TEST_CHECK(!std::get<bool>(m.get("animation.enabled")));
  m.resetPage("accessibility");
  TEST_CHECK(m.changedCount() == 0);
  TEST_CHECK(!m.displayDirty());
  m.selectWorkspaceOutput(0);
  TEST_CHECK(m.set(setting("output.workspaces"), std::string("Fixed count")));
  TEST_CHECK(m.set(setting("output.workspaces.count"), 5));
  m.selectWorkspaceOutput(1);
  TEST_CHECK(std::get<std::string>(m.get("output.workspaces")) == "Dynamic");
  m.selectWorkspaceOutput(0);
  TEST_CHECK(std::get<int>(m.get("output.workspaces.count")) == 5);
  m.resetPage("workspaces");
  m.selectDisplay(1);
  TEST_CHECK(m.get("output.scale") == Value{125});
  TEST_CHECK(m.set(setting("output.scale"), 150));
  m.selectDisplay(0);
  TEST_CHECK(m.get("output.scale") == Value{100});
  TEST_CHECK(m.displayLayout()[1].width == 1600);
  TEST_CHECK(m.moveDisplay(1, {-1600, 100}));
  TEST_CHECK(m.beginDisplayPreview());
  TEST_CHECK(m.displayPreviewing());
  TEST_CHECK(!m.moveDisplay(0, {0, 100}));
  TEST_CHECK(!m.set(setting("output.scale"), 200));
  m.revertDisplays();
  TEST_CHECK((m.displayLayout()[1].position == DisplayPosition{2560, 0}));
  TEST_CHECK(!m.displayDirty());
  m.selectDisplay(1);
  TEST_CHECK(m.get("output.scale") == Value{125});
  TEST_CHECK(m.set(setting("output.scale"), 150));
  TEST_CHECK(m.beginDisplayPreview());
  m.keepDisplays();
  TEST_CHECK(m.get("output.scale") == Value{150});
  TEST_CHECK(!m.displayDirty());
  TEST_CHECK(m.set(setting("output.enabled"), false));
  TEST_CHECK(m.selectedDisplay() == 0);
  m.selectDisplay(1);
  TEST_CHECK(m.selectedDisplay() == 0);
  TEST_CHECK(!m.set(setting("output.enabled"), false));
  TEST_CHECK(m.setDisplayEnabled(1, true) && !m.displayDirty());
  TEST_CHECK(m.selectedDisplay() == 1);
  TEST_CHECK(m.setDisplayEnabled(0, false) && m.selectedDisplay() == 1);
  m.discardDisplayDraft();
  TEST_CHECK(std::get<bool>(m.get("output.enabled")));

  m.setMonitors({{.name = "HDMI-A-1", .defaults = {{"output.enabled", false}}}, {.name = "DP-1"}});
  TEST_CHECK(m.selectedDisplay() == 1);
  TEST_CHECK(m.setDisplayEnabled(0, true) && m.selectedDisplay() == 0);
  m.discardDisplayDraft();
  TEST_CHECK(m.selectedDisplay() == 1);
  TEST_CHECK(m.setDisplayEnabled(0, true) && m.resetPage("displays"));
  TEST_CHECK(m.selectedDisplay() == 1 && !m.displayDirty());
  TEST_CHECK(!search("blur radius").empty());
  TEST_CHECK(search("zzzz nonexistent").empty());
  TEST_CHECK(!search("hover delay").empty());
  for (const auto* query : {"edit widgets", "widget editor"}) {
    const auto hits = search(query);
    TEST_CHECK(std::ranges::contains(hits, "desktop_widgets.enabled", &SearchHit::settingId));
  }
}
