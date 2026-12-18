#include "core/application_identity.h"
#include "core/files/resource_paths.h"
#include "i18n/i18n.h"
#include "model/model.h"
#include "render/text/glyph_registry.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <limits>
#include <set>

using namespace pollen;

namespace {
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
    assert(!model.moveDisplay(1, {5760, 0}) && !model.displayDirty());
    assert(model.set(setting("output.scale"), std::string("125%")));
    auto layout = model.displayLayout();
    assert(layout[0].width == 3072 && layout[0].height == 1728);
    assert(layout[2].position.x == 3072 && layout[1].position.x == 4992);
    assert(displaysConnected(layout));
    layout[1].position.y = layout[2].bottom();
    assert(!displaysConnected(layout));
    layout[1].position.y = 0;
    assert((snapDisplay(layout, layout[1], {-1180, 15}, 40) == DisplayPosition{-1200, 0}));
    assert((snapDisplay(layout, layout[1], {949, -800}, 40) == DisplayPosition{936, -800}));
    assert((snapDisplay(layout, layout[1], {390, 1750}, 40) == DisplayPosition{390, 1728}));
    assert((snapDisplay(layout, layout[1], {4900, 271}, 40) == DisplayPosition{4992, 280}));
    assert(model.set(setting("output.transform"), std::string("Mirror and rotate 90°")));
    layout = model.displayLayout();
    assert(layout[0].width == 1728 && layout[0].height == 3072 && layout[2].position.x == 1728);
    assert(model.set(setting("output.mode"), std::string("1920 × 1080")));
    assert(model.set(setting("output.scale"), std::string("175%")));
    layout = model.displayLayout();
    assert(layout[0].width == 617 && layout[0].height == 1097);
    assert(model.set(setting("output.enabled"), false));
    assert(!model.moveDisplay(0, {20, 20}) && model.displayLayout().size() == 2);
    assert(model.moveDisplay(1, {-1200, 0}) && model.beginDisplayPreview());
    model.keepDisplays();
    assert(!model.displays().positions.contains(0));
  }

  void registryValues() {
    Model model;
    auto& registry = model.registry;
    const auto& gap = setting("layout.gap");
    const auto& mode = setting("layout.mode");
    const auto& sensitivity = setting("input.mouse.sensitivity");
    const auto& scroll = setting("input.mouse.natural_scroll");
    const auto& duration = setting("animation.duration_ms");

    assert(!registry.find("shell.lang"));
    assert(!registry.load("unknown", 1, {}));
    assert(!registry.reset("unknown"));
    assert(!registry.set("unknown", 1));
    assert(registry.load(gap.id, 16, 12));
    assert(!registry.load(gap.id, 501, 2));
    assert(!registry.load(gap.id, 20, -1));
    assert(model.get(gap) == Value{12} && model.changed(gap));
    assert(registry.reset(gap.id));
    assert(model.get(gap) == Value{16} && !model.changed(gap));
    assert(model.set(gap, 8));
    assert(model.changed(gap) && registry.find(gap.id)->overrideValue == ConfigValue{8});
    assert(!model.set(gap, true));
    assert(model.get(gap) == Value{8} && registry.find(gap.id)->inherited == ConfigValue{16});

    assert(registry.load(mode.id, std::string("dwindle"), {}));
    assert(model.get(mode) == Value{"Dwindle"} && !model.changed(mode));
    assert(!registry.load(mode.id, {}, std::string("Dwindle")));
    assert(model.set(mode, std::string("Stacking")));
    assert(registry.find(mode.id)->overrideValue == ConfigValue{"stacking"});
    assert(model.changedCount("layout") == 2);

    assert(registry.load(sensitivity.id, -0.5, 0.1234));
    assert(model.get(sensitivity) == Value{12});
    assert(registry.find(sensitivity.id)->overrideValue == ConfigValue{0.1234});
    assert(!registry.load(sensitivity.id, 0, {}));
    assert(!registry.load(sensitivity.id, 1.01, {}));
    assert(!registry.load(sensitivity.id, {}, std::numeric_limits<double>::quiet_NaN()));
    assert(model.set(sensitivity, -30));
    assert(registry.find(sensitivity.id)->overrideValue == ConfigValue{-0.3});
    assert(!model.set(sensitivity, 101));
    assert(!model.changed(scroll));
    assert(!registry.load(scroll.id, 0, {}));
    assert(model.set(scroll, false) && model.changed(scroll));
    assert(registry.find(scroll.id)->overrideValue == ConfigValue{false});
    assert(model.resetPage("pointer"));
    assert(model.get(sensitivity) == Value{-50});
    assert(!registry.find(scroll.id)->overrideValue && !registry.find(scroll.id)->inherited);
    assert(model.changedCount("pointer") == 0);

    assert(model.set(duration, 10000));
    assert(!model.set(duration, 10001) && !model.set(duration, 0));
    assert(model.resetPage("layout"));
    assert(model.get(mode) == Value{"Dwindle"} && model.get(gap) == Value{16});
    assert(model.changedCount() == 1 && model.get(duration) == Value{10000});
    assert(model.resetPage("effects"));
    assert(model.get(duration) == Value{250} && model.changedCount() == 0);
  }

  void registryEdits() {
    Model model;
    auto& registry = model.registry;
    const auto& gap = setting("layout.gap");
    const auto& mode = setting("layout.mode");
    const auto& scroll = setting("input.mouse.natural_scroll");
    const auto& speed = setting("input.mouse.sensitivity");
    assert(registry.load(gap.id, 16, 12));
    assert(registry.load(speed.id, {}, 0.1234));
    assert(model.changed(gap) && !registry.find(gap.id)->pending());

    int writes = 0;
    SettingsRegistry::Edits received;
    auto write = [&](const SettingsRegistry::Edits& edits) -> SettingsRegistry::SaveResult {
      ++writes;
      received = edits;
      return {};
    };
    assert(registry.save(Owner::Compositor, write) && writes == 0);
    assert(model.set(gap, 18) && model.set(gap, 12));
    assert(!registry.find(gap.id)->pending());
    assert(model.set(scroll, true) && registry.reset(scroll.id));
    assert(registry.save(Owner::Compositor, write) && writes == 0);

    assert(model.resetPage("layout"));
    assert(!model.changed(gap) && registry.find(gap.id)->pending());
    assert(model.set(mode, std::string("Master")));
    assert(model.set(scroll, false));
    assert(!registry.load(gap.id, 18, 14));
    assert(registry.save(Owner::Shell, write) && writes == 0);
    registry.discard(Owner::Shell);
    const SettingsRegistry::Edits expected{
        {gap.id, std::nullopt},
        {mode.id, std::string("master")},
        {scroll.id, false},
    };
    auto failed = registry.save(Owner::Compositor, [&](const auto& edits) -> SettingsRegistry::SaveResult {
      assert(edits == expected);
      return std::unexpected("write failed");
    });
    assert(!failed && failed.error() == "write failed");
    assert(registry.find(gap.id)->savedOverride == ConfigValue{12});
    assert(model.get(gap) == Value{16} && model.get(mode) == Value{"Master"});
    assert(registry.save(Owner::Compositor, write) && writes == 1 && received == expected);
    assert(registry.save(Owner::Compositor, write) && writes == 1);
    assert(!registry.find(gap.id)->savedOverride);
    assert(model.changed(scroll) && !registry.find(scroll.id)->pending());

    assert(model.set(gap, 10) && model.set(speed, 80));
    assert(registry.reset(mode.id));
    registry.discard(Owner::Compositor);
    assert(model.get(gap) == Value{16} && model.get(mode) == Value{"Master"});
    assert(model.get(speed) == Value{12} && registry.find(speed.id)->overrideValue == ConfigValue{0.1234});
    assert(registry.save(Owner::Compositor, write) && writes == 1);
  }
} // namespace

int main() {
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  registryValues();
  displayLayout();
  registryEdits();
  assert(std::filesystem::is_regular_file(paths::assetPath("pollen.json")));
  assert(std::filesystem::is_regular_file(paths::assetPath("pollen-mark.svg")));
  for (const auto& language : setting("shell.lang").choices) {
    if (!language.empty()) {
      assert(std::filesystem::is_regular_file(paths::assetPath("translations/" + language + ".json")));
      assert(!i18n::Service::instance().lookup("settings.languages." + language).empty());
    }
  }
  for (const auto* catalog : {&settings(), &widgetSettings(), &desktopWidgetSettings()}) {
    for (const auto& field : *catalog) {
      assert(!field.title().empty() && !field.title().starts_with("!!"));
      assert(!i18n::Service::instance().lookup("settings.navigation.groups." + field.group).empty());
    }
  }
  std::set<std::string> ids;
  for (const auto& s : settings()) {
    assert(ids.insert(s.id).second);
    assert(!page(s.page).title().empty());
    if (s.control == Control::Choice || s.control == Control::Segmented || s.control == Control::Application) {
      assert(!s.choices.empty());
    }
    if (s.control == Control::Application) {
      for (const auto& app : s.choices) {
        assert(!application(app).name.empty());
      }
    }
  }
  for (const auto& p : pages()) {
    assert(!p.title().empty() && !p.title().starts_with("!!"));
    assert(!p.summary().empty() && !p.summary().starts_with("!!"));
    assert(GlyphRegistry::contains(p.icon));
    assert(!domain(p.domain).title().empty());
    for (const auto& related : p.related) {
      assert(!page(related).title().empty());
    }
  }
  for (const auto& category : domains()) {
    assert(!category.title().empty() && !category.title().starts_with("!!"));
    assert(!category.summary().empty() && !category.summary().starts_with("!!"));
    assert(GlyphRegistry::contains(category.icon));
    assert(std::filesystem::is_regular_file(paths::assetPath("banners/" + category.id + ".svg")));
    assert(std::ranges::any_of(pages(), [&](const Page& page) { return page.domain == category.id; }));
  }
  assert(page("profile").domain == "personal");
  assert(page("overview").domain == "workflow");
  assert(page("network").domain == "connections");
  assert(page("bluetooth").domain == "connections");
  Model connections;
  assert(connections.set(setting("network.wifi"), false));
  assert(connections.set(setting("bluetooth.enabled"), false));
  assert(connections.resetPage("network"));
  assert(std::get<bool>(connections.get("network.wifi")));
  assert(!std::get<bool>(connections.get("bluetooth.enabled")));
  assert(connections.resetPage("bluetooth") && connections.changedCount() == 0);
  assert(std::ranges::contains(search("connected network"), "network", &SearchHit::pageId));
  assert(std::ranges::contains(search("reconnect trusted devices"), "bluetooth", &SearchHit::pageId));
  assert(setting("shell.avatar_path").pathKind() == PathKind::Image);
  assert(setting("lockscreen.wallpaper").pathKind() == PathKind::Image);
  assert(setting("dock.launcher_custom_image").pathKind() == PathKind::Image);
  assert(setting("wallpaper.directory_light").pathKind() == PathKind::Directory);
  assert(setting("shell.screenshot.directory").pathKind() == PathKind::Directory);
  assert(setting("theme.custom_palette").pathKind() == PathKind::Palette);
  assert(setting("profile.display_name").pathKind() == PathKind::None);
  assert(setting("theme.builtin").choices.front() == "Pollen");

  // Profile edits and reset use a snapshot. Tests never need a system bus or a real account.
  Model account({"Dana Green", "/tmp/example.png"});
  assert(account.changedCount() == 0);
  assert(std::get<std::string>(account.get("profile.portrait")) == "Photo");
  assert(account.set(setting("profile.display_name"), std::string("Kai")));
  assert(account.set(setting("profile.portrait"), std::string("Moon")));
  assert(account.set(setting("shell.avatar_path"), std::string("/tmp/second.png")));
  assert(account.changedCount("profile") == 3);
  assert(account.resetPage("profile"));
  assert(std::get<std::string>(account.get("profile.display_name")) == "Dana Green");
  assert(std::get<std::string>(account.get("shell.avatar_path")) == "/tmp/example.png");
  assert(account.changedCount() == 0);

  Model m;
  m.setMonitors(
      {{.name = "DP-1", .width = 2560, .height = 1440},
       {.name = "eDP-1",
        .width = 1920,
        .height = 1080,
        .defaults = {{"output.mode", std::string("2400 × 1350")}, {"output.scale", std::string("125%")}}}}
  );
  assert(std::get<std::string>(m.get("shell.lang")).empty());
  assert(m.set(setting("shell.lang"), std::string("en")));
  assert(m.resetPage("general"));
  assert(std::get<std::string>(m.get("shell.lang")).empty());
  assert(std::get<std::string>(m.get("profile.portrait")) == "Initials");
  assert(std::get<std::string>(m.get("layout.mode")) == "Stacking");
  for (const auto& [id, defaults] : defaultCollections()) {
    auto& group = m.collections.at(id);
    assert(group.entries.empty());
    const auto& label = setting(group.labelKey);
    assert(label.page == id);
    group.add();
    assert(m.set(label, std::string("First item")));
    const auto first = group.label(0);
    group.add();
    assert(m.set(label, std::string("New item")));
    assert(group.label(group.selected) == "New item");
    assert(!group.move(1));
    assert(group.move(-1));
    assert(group.label(group.selected) == "New item");
    assert(group.remove());
    assert(group.label(0) == first);
    assert(m.changedCount(id) == 1);
    while (group.remove()) {
    }
    assert(!m.set(label, std::string("Missing")));
    assert(m.changedCount(id) == 0);
    assert(m.resetPage(id));
    assert(group.entries == defaults.entries && group.selected == 0);
  }
  m.collections.at("rules").add();
  assert(!m.set(setting("window_rule[].corner_radius"), std::optional<int>(-1)));
  assert(m.set(setting("window_rule[].corner_radius"), std::optional<int>(0)));
  m.collections.at("rules").add();
  assert(!std::get<std::optional<int>>(m.get("window_rule[].corner_radius")));
  assert(m.changedCount("rules") == 1);
  m.resetPage("rules");
  assert(!m.set(setting("control_center.shortcuts"), StringList{"Wi-Fi", "Wi-Fi"}));
  assert(!m.set(setting("plugins.enabled"), StringList{"Unknown"}));
  assert(!m.set(setting("wallpaper.transition"), StringList{"Fade", "Fade"}));
  assert(m.set(setting("plugins.enabled"), StringList{"Timer", "Notes"}));
  m.resetPage("plugins");
  assert(m.set(setting("output.focus_at_startup"), true));
  m.selectDisplay(1);
  assert(m.set(setting("output.focus_at_startup"), true));
  assert(m.set(setting("output.sdr_white"), 400));
  m.selectDisplay(0);
  assert(!std::get<bool>(m.get("output.focus_at_startup")));
  assert(std::get<int>(m.get("output.sdr_white")) == 203);
  assert(m.beginDisplayPreview());
  m.revertDisplays();
  m.selectDisplay(1);
  assert(std::get<int>(m.get("output.sdr_white")) == 203);
  m.selectDisplay(0);
  for (const auto& key :
       {"input.touchpad.drag_lock", "overview.right_button_pan", "animation.windows_in.curve", "scratchpad[].name",
        "shell.screenshot.format", "system.monitor.cpu_poll_seconds", "hot_corners.bottom_left.action",
        "layout.stacking.drop_zone_actions.top_right"}) {
    assert(std::ranges::any_of(search(key), [key](const auto& hit) { return hit.settingId == key; }));
  }
  for (const auto& s : settings()) {
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const auto value = std::get<int>(s.initial);
      assert(value >= s.minimum && value <= s.maximum && s.step > 0);
    }
  }
  m.addDesktopWidget("clock");
  assert(m.desktopWidgets.size() == 1);
  const auto& desktopFields = desktopWidgetSettings();
  const auto shadow = std::ranges::find(desktopFields, "desktop_widget.clock.shadow", &Setting::id);
  assert(shadow != desktopFields.end());
  m.selectDesktopWidget(0);
  assert(m.set(*shadow, false));
  assert(!std::get<bool>(m.get(*shadow)));
  m.addDesktopWidget("clock");
  assert(m.desktopWidgets[0].id != m.desktopWidgets[1].id);
  m.selectDesktopWidget(1);
  assert(std::get<bool>(m.get(*shadow)));
  assert(m.resetPage("desktop-widgets"));
  assert(m.desktopWidgets.empty());
  assert(m.changedCount() == 0);
  assert(m.set(setting("layout.mode"), std::string("Master")));
  assert(std::get<std::string>(m.get("layout.mode")) == "Master");
  assert(m.changedCount("layout") == 1);
  assert(!m.set(setting("layout.mode"), std::string("Bogus")));
  assert(!m.set(setting("layout.gap"), -1));
  m.resetPage("layout");
  assert(m.changedCount() == 0);
  assert(m.bindings.items().empty());
  const auto allActions = matchingActions("", "All");
  assert(allActions.size() == actions().size());
  for (const auto& matches : {allActions, matchingActions("window", "All")}) {
    std::set<std::string_view> groups;
    std::string_view previous;
    for (const auto* action : matches) {
      if (previous != action->group) {
        assert(groups.insert(action->group).second);
        previous = action->group;
      }
    }
    assert(groups.size() > 1);
  }
  const auto close = matchingActions("CLOSE focused", "Windows");
  assert(std::ranges::contains(close, findAction("window-close")));
  assert(matchingActions("window-close", "Apps").empty());
  assert(matchingActions("not-an-action", "All").empty());
  assert(matchingActions("workspace-switch", "All").at(0)->name == "workspace-switch");
  assert(matchingActions("spawn", "All").at(0)->name == "spawn");
  for (const auto& action : actions()) {
    assert(std::ranges::contains(allActions, &action));
    assert(!action.title().empty() && !action.title().starts_with("!!"));
  }
  assert(!Binding{}.usesAdvancedOptions());
  assert(!Binding{.repeat = false}.usesAdvancedOptions());
  assert(Binding{.allowLocked = true}.usesAdvancedOptions());
  assert(Binding{.allowInhibited = true}.usesAdvancedOptions());
  assert(Binding{.cooldownMs = 50}.usesAdvancedOptions());
  assert(Binding{.context = "resize"}.usesAdvancedOptions());
  assert(Binding{.nextSubmap = "reset"}.usesAdvancedOptions());
  assert(Binding{.action = "submap resize"}.usesAdvancedOptions());
  assert(Binding{.release = "submap reset"}.usesAdvancedOptions());
  const auto overview = matchingActions("overview", "Overview");
  assert(overview.size() == 3);
  assert(!findAction("overview-close")->toggle());
  for (const auto* name : {"overview-open", "overview-toggle"}) {
    const auto* action = findAction(name);
    assert(std::ranges::contains(overview, action));
    const auto spread = action->toggle().value();
    assert(spread.checked(name) == false && spread.command(false) == name);
    assert(spread.command(true) == action->name + " spread");
    assert(spread.checked(action->name + " 'spread'") == true);
    assert(actionName(spread.command(true)) == name);
    assert(matchingActions(spread.command(true), "All").front() == action);
  }
  const auto spread = matchingActions("toggle spread", "All");
  assert(spread.size() == 1 && spread.front()->title() == "Toggle overview");
  assert(actionLabel("overview-toggle spread") == "Toggle spread overview");
  assert(actionLabel("overview-toggle") == "Toggle workspace overview");
  assert(actionLabel("overview-open") == "Open workspace overview");
  assert(actionLabel("overview-open spread") == "Open spread overview");
  const auto* logout = findAction("session-quit");
  assert(matchingActions("ask before logging out", "All").at(0) == logout);
  const auto confirm = logout->toggle().value();
  assert(confirm.checked("session-quit") == true && confirm.command(true) == "session-quit");
  assert(confirm.checked("session-quit skip-confirmation") == false);
  assert(confirm.command(false) == "session-quit skip-confirmation");
  assert(actionLabel(confirm.command(true)) == "Log out");
  assert(actionLabel(confirm.command(false)) == "Log out without confirmation");
  assert(bindingMatches({.action = "window-close", .release = confirm.command(false)}, "log out"));
  assert(m.bindings.validate({.trigger = "Mod+O", .action = "overview-open other"}));
  assert(m.bindings.validate({.trigger = "Mod+Q", .release = "session-quit skip-confirmation spread"}));
  assert(actionLabel("scratchpad-toggle Music") == "Toggle scratchpad · Music");
  assert(actionLabel("spawn noctalia msg media toggle") == "Play or pause");
  assert(actionLabel("spawn noctalia msg volume-up") == "Raise volume");
  assert(actionLabel("spawn noctalia msg brightness-down") == "Decrease brightness");
  assert(actionLabel("spawn my-program") == "Launch my-program");
  assert(actionName("spawn overview-toggle spread") == "spawn");
  assert(canonicalTrigger("Mod+Shift+1") == canonicalTrigger("Shift+Super+1"));
  assert(!canonicalTrigger("Mod+"));
  assert(!canonicalTrigger("Mod++A"));
  assert(!canonicalTrigger("Ctrl+Control+A"));
  assert(canonicalTrigger("Mod+Shift+Space", "Shift") == canonicalTrigger("Shift+Space"));
  assert(canonicalTrigger("Ctrl+Mod+WheelUp", "Ctrl") == canonicalTrigger("Ctrl+WheelUp"));
  assert(canonicalTrigger("Mod+Alt", "Alt") == canonicalTrigger("Alt"));
  assert(canonicalTrigger("Mod+Super+MouseLeft", "Super") == canonicalTrigger("Super+MouseLeft"));
  assert(!canonicalTrigger("Mod+Mod+T"));
  assert(scratchpadTarget(R"(scratchpad-toggle 'Project A')") == "Project A");
  const std::string_view quoted = R"(A "quote" and \ backslash)";
  assert(scratchpadTarget(scratchpadCommand("scratchpad-toggle", quoted)) == quoted);
  assert(!scratchpadTarget("spawn scratchpad-toggle Music"));
  assert(m.scratchpadBindingError({.trigger = "Ctrl+F12", .action = "scratchpad-toggle Missing"}));
  assert(m.scratchpadBindingError({.trigger = "Ctrl+F12", .release = "scratchpad-toggle too many"}));
  assert(!canonicalTrigger("WheelDown"));
  assert(canonicalTrigger("Mod+WheelDown"));
  assert(canonicalTrigger("Mod"));
  Binding binding{.trigger = "Mod+Q", .action = "window-close", .release = {}, .context = {}, .nextSubmap = {}};
  assert(m.bindings.save(binding));
  assert(m.bindings.validate(binding));
  assert(m.bindings.conflict("Super+Q", {}));
  assert(!m.bindings.conflict("Mod+Q", {}, 0));
  assert(!m.bindings.conflict("Mod+Q", "resize"));
  assert(!m.bindings.conflict("Mod+W", {}));
  m.bindings.remove(0);
  binding.trigger = "Ctrl+Alt+F12";
  assert(m.bindings.save(binding));
  assert(m.bindings.items().size() == 1);
  binding.release = "window-close";
  binding.action.clear();
  binding.context = "navigation";
  binding.nextSubmap = "reset";
  binding.cooldownMs = 250;
  assert(m.bindings.save(binding, 0));
  assert(m.bindings.items().at(0) == binding);
  Binding draft;
  draft.action = "submap resize";
  draft.nextSubmap = "navigation";
  assert(m.bindings.submaps(draft) == StringList({"navigation", "resize"}));
  assert(bindingMatches(draft, "navigation"));
  draft.trigger = "Ctrl+F12";
  assert(!m.bindings.validate(draft));
  draft.action = "submap reset";
  assert(!m.bindings.validate(draft));
  assert(m.bindings.submaps(draft) == StringList({"navigation"}));
  draft.action = "submap disable";
  assert(m.bindings.validate(draft));
  draft.action = "window-close";
  draft.context = "bad]";
  assert(m.bindings.validate(draft));
  draft.context.clear();
  draft.action = "spawn  ";
  assert(m.bindings.validate(draft));
  m.bindings.remove(0);
  assert(m.bindings.items().empty());
  assert(!m.set(setting("defaults.browser"), std::string("kitty.desktop")));
  assert(m.set(setting("defaults.browser"), std::string("chromium.desktop")));
  m.resetPage("apps");
  assert(m.changedCount() == 0);
  assert(setting("audio.sound_theme").choices.front() == "freedesktop");
  assert(setting("audio.spectrum_frame_rate").control == Control::Choice);
  assert(!m.set(setting("audio.spectrum_frame_rate"), std::string("61")));
  assert(setting("bar.font_family").control == Control::FontFamily);
  assert(setting("bar.font_weight").control == Control::FontWeight);
  assert(setting("widget.common.color").control == Control::Color);
  assert(setting("widget.volume.device").control == Control::Segmented);
  assert(setting("widget.sysmon.stat").control == Control::Choice);
  assert(setting("bar.position").control == Control::Segmented);
  assert(setting("bar.auto_hide_mode").control == Control::Segmented);
  assert(setting("dock.auto_hide_mode").control == Control::Segmented);
  assert(setting("wallpaper.transition").control == Control::MultiSelect);
  assert(setting("lockscreen.transition").control == Control::MultiSelect);
  assert(setting("control_center.hidden_tabs").control == Control::MultiSelect);
  assert(setting("control_center.shortcuts").control == Control::List);
  for (const auto* id :
       {"input.tablet.map_to_output", "input.touch.map_to_output", "general.xwayland_primary_output"}) {
    assert(setting(id).control == Control::Choice);
    assert(setting(id).choices == setting("workspace[].output").choices);
  }
  assert(setting("theme.mode").control == Control::Segmented);
  assert(!m.set(setting("theme.mode"), std::string("Bogus")));
  assert(setting("shell.clipboard_history_max_entries").control == Control::Stepper);
  assert(setting("input.cursor.hide_timeout_ms").control == Control::Stepper);
  assert(setting("layout.struts.left").control == Control::Stepper);
  assert(setting("animation.windows_drag.settle_after_pause_s").unit == "ms");
  const auto& glyphSize = setting("appearance.title_bar.button_glyph_size");
  assert(glyphSize.control == Control::OptionalStepper && !std::get<std::optional<int>>(m.get(glyphSize)));
  assert(!m.set(glyphSize, std::optional<int>(0)));
  assert(setting("bar.auto_hide_delay_ms").control == Control::Stepper);
  assert(setting("bar.margin_ends").control == Control::Length);
  assert(setting("dock.auto_hide_reveal_delay_ms").control == Control::Stepper);
  assert(m.moveWidget("bar.start", 0, "bar.center", 1));
  assert(std::get<StringList>(m.get("bar.center")).back() == "launcher");
  assert(std::get<StringList>(m.get("bar.start")).size() == 2);
  assert(m.moveWidget("bar.center", 1, "bar.start", 0));
  assert(std::get<StringList>(m.get("bar.start")).front() == "launcher");
  assert(m.addBar("secondary"));
  assert(m.addMonitorOverride(false, "DP-1"));
  assert(m.inherited(setting("bar.thickness")));
  assert(m.set(setting("bar.thickness"), 45));
  assert(!m.inherited(setting("bar.thickness")));
  m.selectMonitorScope(false, "");
  assert(std::get<int>(m.get("bar.thickness")) == 34);
  m.selectMonitorScope(false, "DP-1");
  assert(std::get<int>(m.get("bar.thickness")) == 45);
  m.resetInherited(setting("bar.thickness"));
  assert(std::get<int>(m.get("bar.thickness")) == 34);
  m.removeMonitorOverride(false);
  m.deleteBar();
  assert(m.set(setting("accessibility.reduce_motion"), true));
  assert(!std::get<bool>(m.get("shell.animation.enabled")));
  assert(!std::get<bool>(m.get("animation.enabled")));
  m.resetPage("accessibility");
  assert(m.changedCount() == 0);
  assert(!m.displayDirty());
  m.selectWorkspaceOutput(0);
  assert(m.set(setting("output.workspaces"), std::string("Fixed count")));
  assert(m.set(setting("output.workspaces.count"), 5));
  m.selectWorkspaceOutput(1);
  assert(std::get<std::string>(m.get("output.workspaces")) == "Dynamic");
  m.selectWorkspaceOutput(0);
  assert(std::get<int>(m.get("output.workspaces.count")) == 5);
  m.resetPage("workspaces");
  m.selectDisplay(1);
  assert(std::get<std::string>(m.get("output.scale")) == "125%");
  assert(m.set(setting("output.scale"), std::string("150%")));
  m.selectDisplay(0);
  assert(std::get<std::string>(m.get("output.scale")) == "100%");
  assert(m.displayLayout()[1].width == 1600);
  assert(m.moveDisplay(1, {-1600, 100}));
  assert(m.beginDisplayPreview());
  assert(m.displayPreviewing());
  assert(!m.moveDisplay(0, {0, 100}));
  assert(!m.set(setting("output.scale"), std::string("200%")));
  m.revertDisplays();
  assert((m.displayLayout()[1].position == DisplayPosition{2560, 0}));
  assert(!m.displayDirty());
  m.selectDisplay(1);
  assert(std::get<std::string>(m.get("output.scale")) == "125%");
  assert(m.set(setting("output.scale"), std::string("150%")));
  assert(m.beginDisplayPreview());
  m.keepDisplays();
  assert(std::get<std::string>(m.get("output.scale")) == "150%");
  assert(!m.displayDirty());
  assert(m.set(setting("output.enabled"), false));
  m.selectDisplay(0);
  assert(!m.set(setting("output.enabled"), false));
  m.discardDisplayDraft();
  assert(std::get<bool>(m.get("output.enabled")));
  assert(!search("blur radius").empty());
  assert(search("zzzz nonexistent").empty());
  assert(!search("hover delay").empty());
  for (const auto* query : {"edit widgets", "widget editor"}) {
    const auto hits = search(query);
    for (const auto* id : {"desktop_widgets.enabled", "lockscreen_widgets.enabled"}) {
      assert(std::ranges::find(hits, id, &SearchHit::settingId) != hits.end());
    }
  }
}
