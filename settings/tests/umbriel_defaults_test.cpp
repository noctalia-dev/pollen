#include "core/application_identity.h"
#include "i18n/i18n.h"
#include "umbriel/store.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <glib.h>

namespace {
  using namespace pollen;
  namespace fs = std::filesystem;

  void checkDefaults(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    assert(model.changedCount() == 0);
    assert(model.get("layout.gap") == setting("layout.gap").initial);
    assert(model.get("input.keyboard.numlock_toggle") == Value{true});
    assert(model.collections.at("rules").entries.size() == 6);
    assert(model.collections.at("layers").entries.size() == 2);
    assert(!model.bindings.conflict("Ctrl+Alt+1", {}));
    assert(store.save(model) && !fs::exists(path));

    const auto& numlock = setting("input.keyboard.numlock_toggle");
    assert(model.set(numlock, false) && store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc.size() == 1 && doc["input"]["keyboard"]["numlock_toggle"] == false);
    assert(model.set(numlock, true) && store.save(model));
    assert(toml::parse_file(path.string()).empty());
  }

  void checkShortcuts(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    auto& bindings = model.bindings;
    const auto& items = bindings.items();
    const auto count = items.size();
    const auto found = std::ranges::find(items, "Mod+Q", &Binding::trigger);
    assert(found != items.end() && found->action == "window-close" && !found->repeat);
    const auto index = static_cast<std::size_t>(found - items.begin());
    const Binding original{.trigger = "Mod+Q", .action = "window-close", .repeat = false};
    assert(bindings.isDefault(index) && bindings.conflict("Super+Q", {}));
    auto edit = original;
    edit.trigger = "Ctrl+Alt+1";
    assert(!bindings.save(edit, index));
    edit.trigger = original.trigger;
    edit.action.clear();
    edit.release = "overview-open";
    assert(!bindings.save(edit, index));
    edit.release.clear();
    edit.action = "overview-open";
    assert(bindings.save(edit, index));
    assert(items.size() == count && bindings.local().size() == 1);
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc.size() == 1 && doc["keybinds"].as_table()->size() == 1);
    assert(doc["keybinds"]["Mod+Q"]["action"] == "overview-open");
    assert(store.load(model));
    assert(items.size() == count && items.front() == edit);
    assert(bindings.hasDefault(0) && !bindings.isDefault(0));
    assert(std::ranges::count(items, "Mod+Q", &Binding::trigger) == 1);
    edit.repeat = true;
    edit.cooldownMs = 80;
    assert(bindings.save(edit, 0) && store.save(model));
    assert(toml::parse_file(path.string())["keybinds"]["Mod+Q"]["repeat"] == true);
    assert(store.load(model) && items.front() == edit);
    bindings.remove(0);
    assert(!bindings.changed() && std::ranges::contains(items, original));
    assert(store.save(model) && toml::parse_file(path.string()).empty());

    const auto media = std::ranges::find(items, "XF86AudioMute", &Binding::trigger);
    assert(media != items.end() && media->allowLocked);
    auto mute = *media;
    mute.allowLocked = false;
    assert(bindings.save(mute, static_cast<std::size_t>(media - items.begin())) && store.save(model));
    assert(toml::parse_file(path.string())["keybinds"]["XF86AudioMute"]["allow_when_locked"] == false);
    assert(store.load(model) && items.front() == mute);
    assert(model.resetPage("shortcuts") && store.save(model));
    std::ofstream(path) << "[keybinds]\n'Shift+Mod+Space'='overview-open'\n";
    assert(!store.load(model));
    std::ofstream(path) << "";
  }

  void checkRules(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    auto& rules = model.collections.at("rules");
    rules.selected = 1;
    const auto& floating = setting("window_rule[].default_floating");
    assert(rules.fixedMatch() && !rules.remove());
    assert(!model.set(setting(rules.labelKey), std::string("Other")));
    assert(model.get(floating) == Value{"Yes"} && !model.changed(floating));
    assert(model.set(floating, std::string("No")) && model.changed(floating));
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc.size() == 1 && doc["window_rule"].as_array()->size() == 1);
    const auto row = doc["window_rule"][0];
    assert(row["match"]["app_id"] == "^dev.noctalia.Noctalia$");
    assert(row["default_floating"] == false && !row["default_floating_size_px"]);
    assert(store.load(model));
    auto& reopened = model.collections.at("rules");
    assert(reopened.entries.size() == 6 && reopened.fixedMatch() && model.get(floating) == Value{"No"});
    assert(model.get("window_rule[].default_floating_size_px.width") == Value{std::optional(1020)});
    assert(reopened.remove() && model.get(floating) == Value{"Yes"});
    assert(store.save(model) && toml::parse_file(path.string()).empty());

    const auto& blur = setting("layer_rule[].blur");
    assert(model.get(blur) == Value{"Yes"});
    assert(model.set(blur, std::string("No")) && store.save(model));
    const auto layers = toml::parse_file(path.string());
    assert(layers["layer_rule"][0]["blur"] == false && !layers["layer_rule"][0]["blur_popups"]);
    assert(store.load(model) && model.get(blur) == Value{"No"});
    assert(model.resetPage("layers") && store.save(model));
    assert(toml::parse_file(path.string()).empty());
  }
  std::size_t bindingIndex(const BindingStore& store, std::string_view keys) {
    const auto& items = store.items();
    const auto it = std::ranges::find(items, keys, &Binding::trigger);
    assert(it != items.end());
    return static_cast<std::size_t>(it - items.begin());
  }

  void checkModifier(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    auto& bindings = model.bindings;
    const auto& items = bindings.items();
    const auto count = items.size();
    assert(bindings.overlaps("Super").empty());
    assert(model.set(setting("general.mod_key"), std::string("Shift")));
    const auto move = bindingIndex(bindings, "Mod+Shift+Space");
    const auto toggle = bindingIndex(bindings, "Mod+Space");
    assert(bindings.overlaps("Shift").at(move) == toggle);
    assert(items.size() == count && !bindings.changed());
    assert(bindings.conflict("Shift+Space", {}) && !bindings.conflict("Shift+Space", "resize"));
    auto edit = items[move];
    edit.cooldownMs = 23;
    assert(bindings.save(edit, move));
    assert(store.save(model) && store.load(model));
    assert(items.size() == count && items[bindingIndex(bindings, edit.trigger)] == edit);
    assert(items[bindingIndex(bindings, "Mod+Space")].action == "scratchpad-toggle");
    assert(model.resetPage("keyboard") && model.resetPage("shortcuts"));
    assert(store.save(model) && toml::parse_file(path.string()).empty());

    // A literal Super and a configurable Mod are different Umbriel bindings even when the keys overlap.
    std::ofstream(path) << "[keybinds]\n'Super+Q'='overview-open'\n";
    assert(store.load(model));
    assert(items.size() == count + 1);
    assert(
        !bindings.overlaps("Super").empty() && bindings.overlaps("Ctrl").contains(bindingIndex(bindings, "Mod+Space"))
    );
    assert(!bindings.overlaps("Ctrl").contains(bindingIndex(bindings, "Super+Q")));
    assert(model.resetPage("shortcuts") && store.save(model));
  }

  void checkScratchpads(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    const auto& field = setting("scratchpad[].name");
    const auto& target = setting("window_rule[].default_scratchpad");
    auto& pads = model.collections.at("scratchpads");
    auto& rules = model.collections.at("rules");
    auto& bindings = model.bindings;
    const auto& items = bindings.items();
    const auto initial = items.size();
    assert(model.scratchpadTargets() == StringList{"default"});
    assert(!model.set(target, std::string("Missing")));
    rules.add();
    assert(model.set(setting(rules.labelKey), std::string("app")));
    assert(model.set(target, std::string("default")));
    assert(bindings.save({.trigger = "Ctrl+F10", .action = "spawn scratchpad-toggle", .release = "scratchpad-toggle"}));
    pads.add();
    assert(!model.set(field, std::string("default")));
    assert(!model.set(field, std::string(" ")));
    assert(model.set(field, std::string("My Notes")));
    assert(model.get(target) == Value{"My Notes"});
    assert(bindings.local().size() == 5 && items.size() == initial + 1);
    for (const auto* keys : {"Mod+Space", "Mod+Shift+Space", "Mod+Ctrl+Space", "Mod+Tab"}) {
      assert(scratchpadTarget(items[bindingIndex(bindings, keys)].action) == "My Notes");
    }
    assert(items.front().action == "spawn scratchpad-toggle");
    assert(items.front().release == R"(scratchpad-toggle "My Notes")");
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc["keybinds"].as_table()->size() == 5);
    assert(doc["window_rule"][0]["default_scratchpad"] == "My Notes");
    assert(model.set(field, std::string("Work")));
    assert(items.front().release == "scratchpad-toggle Work");
    pads.add();
    assert(!model.set(field, std::string("Work")));
    assert(model.set(field, std::string("Music")));
    assert(model.get(target) == Value{"Work"});
    assert(!model.resetPage("shortcuts"));
    assert(!model.restoreShortcut(bindingIndex(bindings, "Mod+Space")));
    assert(model.restoreShortcut(bindingIndex(bindings, "Mod+Space"), "Music"));
    assert(model.scratchpadReferenced("Music"));
    pads.selected = 0;
    assert(!model.removeScratchpad() && !model.removeScratchpad("Work") && !model.removeScratchpad("Missing"));
    assert(model.get(target) == Value{"Work"} && pads.entries.size() == 2);
    assert(model.removeScratchpad("Music") && model.get(target) == Value{"Music"});
    assert(!model.scratchpadReferenced("Work"));
    assert(store.save(model) && store.load(model));
    assert(model.get(target) == Value{"Music"});
    assert(model.removeScratchpad() && model.get(target) == Value{"default"});
    assert(bindings.local().size() == 1 && bindings.local().front().release == "scratchpad-toggle");
    assert(store.save(model));
    assert(!toml::parse_file(path.string()).contains("scratchpad"));
    assert(model.resetPage("shortcuts") && model.resetPage("rules") && store.save(model));
    assert(toml::parse_file(path.string()).empty());
  }

  void checkRuleDrafts(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    auto& rules = model.collections.at("rules");
    const auto original = rules.entries;
    const auto& app = setting("window_rule[].match.app_id");
    const auto& blur = setting("window_rule[].blur");
    const auto& workspace = setting("window_rule[].default_workspace");
    model.editRule(0);
    assert(!model.set(app, std::string("firefox")));
    assert(model.set(blur, std::string("No")));
    assert(model.get(blur) == Value{"No"} && rules.entries == original);
    assert(store.save(model) && toml::parse_file(path.string()).empty());
    model.ruleDraft.reset();
    assert(model.get(blur) == Value{"Yes"});

    model.editRule({});
    assert(model.set(app, std::string("^firefox$")));
    assert(!model.applyRule() && rules.entries == original);
    assert(model.set(workspace, std::string("2")));
    assert(model.applyRule() && !model.ruleDraft);
    assert(rules.entries.size() == original.size() + 1);
    assert(store.save(model) && store.load(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc["window_rule"].as_array()->size() == 1);
    assert(doc["window_rule"][0]["match"]["app_id"] == "^firefox$");
    assert(doc["window_rule"][0]["default_workspace"] == 2);
    assert(model.get(workspace) == Value{"2"});
    model.editRule(model.collections.at("rules").selected);
    assert(model.set(workspace, std::string("Work")));
    assert(model.applyRule() && store.save(model));
    assert(toml::parse_file(path.string())["window_rule"][0]["default_workspace"] == "Work");
    model.editRule(model.collections.at("rules").selected);
    model.ruleDraft->entry.resetField(app.id);
    assert(model.set(blur, std::string("Yes")));
    model.ruleDraft->entry.resetField(workspace.id);
    assert(model.applyRule() && store.save(model));
    const auto saved = toml::parse_file(path.string());
    assert(!saved["window_rule"][0]["match"] && !saved["window_rule"][0]["default_workspace"]);
    assert(saved["window_rule"][0]["blur"] == true);
    assert(model.resetPage("rules") && store.save(model));
  }

  void checkRulePatterns(const fs::path& path) {
    using Mode = RulePattern::Mode;
    const std::string app = R"(dev.app+[beta]$)";
    for (auto mode : {Mode::Is, Mode::Contains, Mode::StartsWith, Mode::EndsWith}) {
      const RulePattern pattern{mode, app};
      const auto parsed = RulePattern::parse(pattern.expression());
      assert(parsed.text == app && parsed.mode == mode && parsed.valid());
    }
    assert((RulePattern{Mode::Is, app}.expression() == R"(^dev\.app\+\[beta\]\$$)"));
    assert(RulePattern::parse("^$").mode == Mode::Regex);
    assert(RulePattern::parse("^a|b$").mode == Mode::Regex);
    assert(!RulePattern::parse("[").valid());
    assert(!RulePattern{}.valid());

    Model model;
    umbriel::Store store;
    assert(store.load(model));
    model.editRule({});
    const StringList apps{"^firefox$", "^chromium$"};
    assert(model.set(setting("window_rule[].match.app_id"), apps));
    assert(model.set(setting("window_rule[].match.layout"), StringList{"Scrolling", "Master"}));
    assert(model.set(setting("window_rule[].match.is_focused"), std::string("No")));
    assert(model.set(setting("window_rule[].default_floating_size.width"), 65));
    assert(model.set(setting("window_rule[].default_scrolling_column_order"), std::optional(-2)));
    assert(model.set(setting("window_rule[].title_bar_buttons"), StringList{"Close", "Minimize"}));
    assert(model.set(setting("window_rule[].title_bar_button_glyph_stroke"), 125));
    assert(model.set(setting("window_rule[].border_color_focused"), std::string("#ff8800")));
    const auto fields = model.ruleDraft->entry.fields;
    assert(model.applyRule() && store.save(model) && store.load(model));
    const auto& rules = model.collections.at("rules");
    assert(rules.entries.back().fields == fields && rules.label(rules.selected) == "^firefox$, ^chromium$");
    const auto doc = toml::parse_file(path.string());
    const auto rule = doc["window_rule"][0];
    assert(rule["match"]["app_id"][1] == "^chromium$" && rule["match"]["layout"][0] == "scrolling");
    assert(rule["match"]["is_focused"] == false && rule["default_floating_size"]["width"] == 0.65);
    assert(rule["title_bar_button_glyph_stroke"] == 1.25 && rule["title_bar_buttons"][0] == "close");
    assert(rule["default_scrolling_column_order"] == -2 && rule["border_color_focused"] == "#ff8800");
    assert(model.resetPage("rules") && store.save(model));
  }

  void checkRuleOrder(const fs::path& path) {
    std::ofstream(path) << R"(
[[window_rule]]
match.app_id = "^dev.noctalia.Noctalia$"
default_floating = false

[[window_rule]]
title_bar_button_gap = 2

[[window_rule]]
match.app_id = "^dev.noctalia.Noctalia$"
opacity = 0.75
)";
    Model model;
    umbriel::Store store;
    const auto original = toml::parse_file(path.string());
    assert(store.load(model));
    const auto& group = model.collections.at("rules");
    assert(group.entries.size() == 8);
    assert(model.set(setting("layout.gap"), 25) && store.save(model));
    assert(toml::parse_file(path.string())["window_rule"] == original["window_rule"]);
  }
} // namespace

int main() {
  g_autofree char* home = g_dir_make_tmp("pollen-defaults-XXXXXX", nullptr);
  assert(home && g_setenv("XDG_CONFIG_HOME", (fs::path(home) / "config").c_str(), true));
  assert(g_setenv("HOME", home, true));
  g_unsetenv("XDG_STATE_HOME");
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  const auto dir = fs::path(home) / "config" / "umbriel";
  fs::create_directories(dir);
  const auto path = fs::path(home) / ".local" / "state" / "pollen" / "umbriel.toml";
  const std::string standalone = "layout.gap = 73\n[keybinds]\n'Mod+Q'='spawn foot'\n'Ctrl+Alt+1'='spawn foot'\n"
                                 "[[window_rule]]\nmatch.app_id='Standalone'\n";
  std::ofstream(dir / "config.toml") << standalone;
  checkDefaults(path);
  checkShortcuts(path);
  checkRules(path);
  checkModifier(path);
  checkScratchpads(path);
  checkRuleDrafts(path);
  checkRulePatterns(path);
  checkRuleOrder(path);
  assert(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 1);
  std::ifstream config(dir / "config.toml");
  assert(std::string(std::istreambuf_iterator<char>(config), {}) == standalone);
  fs::remove_all(home);
}
