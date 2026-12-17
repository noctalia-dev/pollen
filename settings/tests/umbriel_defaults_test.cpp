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
    std::ofstream(path) << "[keybinds]\n'Super+Q'='overview-open'\n";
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
  assert(home && g_setenv("XDG_CONFIG_HOME", home, true));
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  const auto dir = fs::path(home) / "umbriel";
  fs::create_directory(dir);
  const auto path = dir / "settings.toml";
  const std::string standalone = "layout.gap = 73\n[keybinds]\n'Mod+Q'='spawn foot'\n'Ctrl+Alt+1'='spawn foot'\n"
                                 "[[window_rule]]\nmatch.app_id='Standalone'\n";
  std::ofstream(dir / "config.toml") << standalone;
  checkDefaults(path);
  checkShortcuts(path);
  checkRules(path);
  checkRuleOrder(path);
  std::ifstream config(dir / "config.toml");
  assert(std::string(std::istreambuf_iterator<char>(config), {}) == standalone);
  fs::remove_all(home);
}
