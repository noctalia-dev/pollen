#include "core/application_identity.h"
#include "i18n/i18n.h"
#include "model/model.h"
#include "umbriel/store.h"

#include <algorithm>
#include <cassert>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <glib/gstdio.h>
#include <sys/file.h>
#include <toml++/toml.hpp>

namespace {
  using namespace pollen;
  namespace fs = std::filesystem;

  std::string read(const fs::path& path) {
    std::ifstream input(path);
    assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
  }

  void roundTrip(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    assert(store.save(model));
    assert(!fs::exists(path.parent_path()));

    assert(model.set(setting("layout.gap"), 14));
    assert(model.set(setting("layout.mode"), std::string("Dwindle")));
    assert(model.set(setting("input.mouse.sensitivity"), -30));
    assert(model.set(setting("input.mouse.natural_scroll"), false));
    assert(model.set(setting("animation.duration_ms"), 450));
    assert(store.save(model));
    assert(!fs::exists(g_getenv("XDG_CONFIG_HOME")));
    assert((fs::status(path).permissions() & (fs::perms::group_all | fs::perms::others_all)) == fs::perms::none);
    const auto doc = toml::parse_file(path.string());
    assert(doc.size() == 3 && !doc.contains("keybinds"));
    assert(doc["layout"]["mode"] == "dwindle");
    assert(doc["layout"]["gap"] == 14);
    assert(doc["input"]["mouse"]["sensitivity"] == -0.3);
    assert(doc["input"]["mouse"]["natural_scroll"] == false);
    assert(doc["animation"]["duration_ms"] == 450);

    Model reopened;
    assert(reopened.registry.load("layout.gap", 73, {}));
    assert(store.load(reopened));
    assert(reopened.get("layout.gap") == Value{14});
    assert(reopened.get("layout.mode") == Value{"Dwindle"});
    assert(reopened.get("input.mouse.sensitivity") == Value{-30});
    assert(reopened.changedCount() == 5);
    assert(reopened.registry.reset("layout.gap"));
    assert(reopened.get("layout.gap") == setting("layout.gap").initial);
    assert(store.save(reopened));
    auto updated = toml::parse_file(path.string());
    assert(!updated["layout"]["gap"] && updated["layout"]["mode"] == "dwindle");
    assert(reopened.resetPage("layout"));
    assert(store.save(reopened));
    assert(!toml::parse_file(path.string()).contains("layout"));
    assert(reopened.resetPage("pointer") && reopened.resetPage("effects"));
    assert(store.save(reopened));
    assert(toml::parse_file(path.string()).empty());
  }

  void shortcuts(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model) && !model.bindings.changed());
    Binding simple{.trigger = "Ctrl+Alt+F9", .action = "window-close"};
    Binding advanced{
        .trigger = "Ctrl+F12",
        .action = "spawn kitty",
        .release = "overview-close",
        .context = "resize",
        .nextSubmap = "reset",
        .repeat = false,
        .allowLocked = true,
        .allowInhibited = true,
        .cooldownMs = 150
    };
    assert(model.bindings.save(simple) && model.bindings.save(advanced));
    for (const auto* trigger : {"Mod", "Ctrl+WheelUp"}) {
      Binding invalid{.trigger = trigger, .release = "window-close"};
      assert(!model.bindings.save(invalid));
    }
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc.size() == 1 && doc["keybinds"].as_table()->size() == 2);
    assert(doc["keybinds"]["Ctrl+Alt+F9"] == "window-close");
    assert(doc["keybinds"]["submap[resize],Ctrl+F12"]["cooldown_ms"] == 150);
    Model reopened;
    assert(store.load(reopened));
    assert(std::ranges::contains(reopened.bindings.items(), advanced));
    const auto index = static_cast<std::size_t>(
        std::ranges::find(reopened.bindings.items(), simple) - reopened.bindings.items().begin()
    );
    simple.trigger = "Ctrl+Alt+F10";
    assert(reopened.bindings.save(simple, index));
    assert(store.save(reopened));
    assert(!toml::parse_file(path.string())["keybinds"]["Ctrl+Alt+F9"]);
    reopened.bindings.remove(index);
    assert(store.save(reopened));
    assert(store.load(model) && model.bindings.local().size() == 1 && model.bindings.local().front() == advanced);
    assert(model.resetPage("shortcuts") && store.save(model));
    assert(toml::parse_file(path.string()).empty());
  }

  void editCatalog(Model& model) {
    for (const auto& field : settings()) {
      if (!field.globalOverride()) {
        continue;
      }
      auto value = field.initial;
      if (field.control == Control::Choice) {
        value = field.id == "animation.workspaces.style" ? field.choices.front() : field.choices.back();
      }
      if (field.control == Control::OptionalStepper) {
        value = std::optional(field.id == "appearance.title_bar.button_size" ? 22 : field.maximum);
      }
      if (field.control == Control::Toggle) {
        value = !std::get<bool>(value);
      }
      if (field.id == "input.tablet.calibration_matrix") {
        value = "1 0 0 0 1 0";
      }
      if (field.id == "general.autostart") {
        value = StringList{"example"};
      }
      if (field.id == "layout.new_exits_fullscreen") {
        value = StringList{"Tiled", "Pinned"};
      }
      if (field.outputSelector()) {
        value = "HDMI-A-1";
      }
      assert(model.set(field, value));
    }
  }

  void catalogRoundTrip(const fs::path& path) {
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    editCatalog(model);
    assert(store.save(model));
    Model reopened;
    assert(store.load(reopened));
    for (const auto& field : settings()) {
      if (!field.globalOverride()) {
        continue;
      }
      assert(model.get(field) == reopened.get(field));
      assert(reopened.registry.find(field.id)->savedOverride == model.registry.find(field.id)->overrideValue);
    }
    const auto doc = toml::parse_file(path.string());
    assert(doc["animation"]["windows_drag"]["settle_after_pause_s"] == 0.25);
    assert(doc["input"]["keyboard"]["layout"] == "gb");
    assert(doc["input"]["tablet"]["calibration_matrix"].as_array()->size() == 6);
    assert(doc["layout"]["new_exits_fullscreen"][0] == "tiled");
    assert(doc["appearance"]["title_bar"]["buttons"][0] == "minimize");
    for (const auto& field : settings()) {
      if (field.globalOverride()) {
        assert(reopened.registry.reset(field.id));
      }
    }
    assert(store.save(reopened));
    assert(toml::parse_file(path.string()).empty());
  }

  void addNamedEntries(Model& model) {
    for (const auto* page : {"devices", "workspace-rules", "scratchpads"}) {
      auto& group = model.collections.at(page);
      group.add();
      assert(model.set(setting(group.labelKey), std::string("Example")));
    }
    assert(model.set(setting("input.device[].sensitivity"), std::optional(25)));
  }

  void writeSample(const fs::path& path, const fs::path& destination) {
    Model model;
    model.setMonitors({{.name = "DP-1", .width = 1920}});
    umbriel::Store store;
    assert(store.load(model));
    editCatalog(model);

    const auto& items = model.bindings.items();
    const auto close = std::ranges::find(items, "Mod+Q", &Binding::trigger);
    assert(close != items.end());
    auto edit = *close;
    edit.action = "overview-open";
    edit.repeat = true;
    edit.cooldownMs = 120;
    assert(model.bindings.save(edit, static_cast<std::size_t>(close - items.begin())));
    assert(model.bindings.save({.trigger = "Ctrl+F12", .action = "window-close", .context = "resize"}));

    addNamedEntries(model);
    model.collections.at("rules").selected = 1;
    assert(model.set(setting("window_rule[].default_floating"), std::string("No")));
    assert(model.set(setting("layer_rule[].blur"), std::string("No")));
    assert(model.set(setting("output.scale"), std::string("150%")));
    assert(model.beginDisplayPreview());
    model.keepDisplays();
    assert(store.save(model));
    fs::copy_file(path, destination);
  }

  void collections(const fs::path& path) {
    std::ofstream(path) << "[[window_rule]]\nmatch.app_id='test'\nopacity=0.71234\nextra=true\n";
    Model model;
    umbriel::Store store;
    assert(store.load(model));
    auto& rules = model.collections.at("rules");
    assert(model.get("window_rule[].opacity") == Value{71});
    assert(model.set(setting("window_rule[].default_floating"), std::string("No")));
    rules.add();
    assert(model.set(setting("window_rule[].match.title"), std::string("New")));
    assert(rules.move(-1));
    addNamedEntries(model);
    auto& layers = model.collections.at("layers");
    layers.add();
    assert(model.set(setting(layers.labelKey), std::string("Example")));
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc["window_rule"][1]["extra"] == true && doc["window_rule"][1]["opacity"] == 0.71234);
    assert(doc["window_rule"][1]["default_floating"] == false);
    assert(doc["input"]["device"][0]["sensitivity"] == 0.25);
    assert(store.load(model));
    assert(model.get("window_rule[].match.title") == Value{"New"});
    for (auto& [page, group] : model.collections) {
      assert(!group.entries.empty());
      assert(model.resetPage(page));
    }
    assert(store.save(model) && toml::parse_file(path.string()).empty());
  }

  void outputs(const fs::path& path) {
    Model model;
    model.setMonitors({{.name = "DP-4", .width = 1920}, {.name = "HDMI.1", .width = 1200}});
    umbriel::Store store;
    assert(store.load(model));
    assert(model.set(setting("output.scale"), std::string("150%")));
    assert(model.set(setting("output.mode"), std::string("1920 × 1080")));
    assert(model.set(setting("output.refresh"), std::string("60 Hz")));
    assert(model.swapDisplays() && model.beginDisplayPreview());
    model.selectWorkspaceOutput(1);
    assert(model.set(setting("output.min_workspaces"), 3));
    assert(store.save(model));
    assert(toml::parse_file(path.string())["output"]["HDMI.1"]["min_workspaces"] == 3);
    assert(model.set(setting("output.workspaces"), std::string("Fixed count")));
    assert(model.set(setting("output.workspaces.count"), 8));
    assert(store.save(model));
    auto fixed = toml::parse_file(path.string());
    assert(fixed["output"]["HDMI.1"]["workspaces"] == 8 && !fixed["output"]["HDMI.1"]["min_workspaces"]);
    assert(model.set(setting("output.workspaces"), std::string("Named")));
    assert(!model.set(setting("output.workspaces.names"), StringList{"Files", "Files"}));
    assert(model.set(setting("output.workspaces.names"), StringList{"Files", "Code"}));
    model.selectWorkspaceOutput(0);
    assert(model.set(setting("output.workspaces"), std::string("Named")));
    assert(!model.set(setting("output.workspaces.names"), StringList{"Code"}));
    model.resetPage("workspaces");
    model.selectWorkspaceOutput(1);
    assert(store.save(model));
    assert(!toml::parse_file(path.string())["output"]["DP-4"]);
    model.keepDisplays();
    assert(store.save(model));
    const auto doc = toml::parse_file(path.string());
    assert(doc["output"]["HDMI.1"]["workspaces"][0] == "Files");
    assert(doc["output"]["DP-4"]["position"][0] == 1200);
    assert(doc["output"]["DP-4"]["mode"] == "1920x1080@60");
    assert(doc["output"]["DP-4"]["scale"] == 1.5);
    assert(store.load(model));
    assert(model.get("output.workspaces") == Value{"Named"});
    assert(model.get("output.scale") == Value{"150%"});
    assert(model.resetPage("workspaces") && store.save(model));
    assert(!toml::parse_file(path.string())["output"]["HDMI.1"]["workspaces"]);
  }

  void preserveOtherSettings(const fs::path& path) {
    const auto config = fs::path(g_getenv("XDG_CONFIG_HOME")) / "umbriel" / "config.toml";
    const std::string handWritten = "# Keep this comment\n[layout]\ngap = 22\n";
    fs::create_directories(config.parent_path());
    std::ofstream(config) << handWritten;
    const std::string source = "[layout]\ngap = 16\n[input.mouse]\nsensitivity = 0.1234\n"
                               "[keybinds]\n'Mod+Q' = 'window-close'\n[[window_rule]]\nopacity = 0.75\n";
    std::ofstream(path) << source;
    Model first, second;
    umbriel::Store store, other;
    assert(store.load(first) && other.load(second));
    assert(store.save(first) && read(path) == source);
    assert(first.set(setting("layout.gap"), 20));
    assert(store.save(first));
    assert(second.set(setting("animation.duration_ms"), 150));
    assert(other.save(second));
    const auto saved = read(path);
    const auto doc = toml::parse(saved);
    assert(doc["layout"]["gap"] == 20 && doc["animation"]["duration_ms"] == 150);
    assert(doc["input"]["mouse"]["sensitivity"] == 0.1234);
    assert(doc["keybinds"]["Mod+Q"] == "window-close");
    assert(doc["window_rule"][0]["opacity"] == 0.75);
    assert(second.set(setting("layout.gap"), 24));
    assert(second.set(setting("animation.duration_ms"), 300));
    assert(!other.save(second));
    assert(second.registry.find("layout.gap")->pending() && second.registry.find("animation.duration_ms")->pending());
    assert(read(path) == saved && read(config) == handWritten);
  }

  void independentChanges(const fs::path& path) {
    std::ofstream(
        path
    ) << "[output.DP-1]\nscale = 1.234567890123\n[output.other]\nscale=2.0\n[keybinds]\n'Mod+Q' = 'window-close'\n";
    Model first, second;
    first.setMonitors({{.name = "DP-1", .width = 1920}});
    umbriel::Store a, b;
    assert(a.load(first) && b.load(second));
    const auto untouched = read(path);
    assert(a.save(first) && read(path) == untouched);
    assert(first.bindings.save({.trigger = "Ctrl+F", .action = "overview-open"}));
    assert(a.save(first));
    assert(second.bindings.save({.trigger = "Ctrl+O", .action = "overview-toggle"}));
    assert(b.save(second));
    const auto doc = toml::parse_file(path.string());
    assert(doc["keybinds"].as_table()->size() == 3);
    assert(doc["output"]["DP-1"]["scale"] == 1.234567890123 && doc["output"]["other"]["scale"] == 2.0);
    first.bindings.remove(0);
    assert(a.save(first));
    assert(second.bindings.save({.trigger = "Mod+Q", .action = "overview-open"}, 0));
    assert(!b.save(second));
    assert(!toml::parse_file(path.string())["keybinds"]["Mod+Q"]);
  }

  void conflictingChords(const fs::path& path) {
    std::ofstream(path) << "";
    Model first, second;
    umbriel::Store a, b;
    assert(a.load(first) && b.load(second));
    assert(first.bindings.save({.trigger = "Ctrl+Alt+1", .action = "window-close"}));
    assert(second.bindings.save({.trigger = "Alt+Ctrl+1", .action = "overview-open"}));
    assert(a.save(first));
    const auto previous = read(path);
    assert(!b.save(second) && read(path) == previous);
  }

  void dependentChanges(const fs::path& path) {
    std::ofstream(path) << "";
    Model first, second;
    umbriel::Store a, b;
    assert(a.load(first) && b.load(second));
    assert(first.bindings.save({.trigger = "Ctrl+F12", .action = "scratchpad-toggle Missing"}));
    assert(!a.save(first) && read(path).empty());
    assert(first.resetPage("shortcuts"));
    first.collections.at("scratchpads").add();
    assert(first.set(setting("scratchpad[].name"), std::string("Notes")));
    assert(a.save(first));
    const auto saved = read(path);
    assert(second.bindings.save({.trigger = "Ctrl+F12", .release = "scratchpad-toggle"}));
    assert(!b.save(second) && read(path) == saved);
    assert(first.resetPage("shortcuts") && a.save(first));
    assert(first.bindings.local().size() == 4);
    assert(first.resetPage("scratchpads") && a.save(first));
    assert(toml::parse_file(path.string()).empty());

    assert(a.load(first) && b.load(second));
    assert(first.set(setting("appearance.title_bar.height"), 16));
    assert(second.set(setting("appearance.title_bar.button_size"), std::optional(20)));
    assert(a.save(first));
    const auto before = read(path);
    assert(!b.save(second) && read(path) == before);
    assert(second.registry.find("appearance.title_bar.button_size")->pending());
    assert(first.registry.set("animation.workspaces.style", std::string("Reveal")));
    assert(!a.save(first) && read(path) == before);
  }

  void rejectedChanges(const fs::path& path) {
    for (const std::string bad :
         {"[layout", "layout = 7", "layout.gap = true", "layout.gap = 501", "layout.gap = 4294967300",
          "layout.mode = 'invalid'", "layout.gap = 12\ninput.mouse.sensitivity = nan"}) {
      std::ofstream(path) << bad;
      Model model;
      umbriel::Store store;
      auto& registry = model.registry;
      assert(registry.load("layout.gap", 30, {}));
      assert(!store.load(model));
      assert(registry.find("layout.gap")->displayed == Value{30});
      assert(registry.set("layout.gap", 10));
      assert(!store.save(model));
      assert(registry.find("layout.gap")->pending() && read(path) == bad);
      std::ofstream(path) << "";
      assert(store.save(model));
      assert(!registry.find("layout.gap")->pending());
    }

    const auto saved = read(path);
    Model locked;
    auto& busy = locked.registry;
    umbriel::Store locker;
    assert(locker.load(locked) && busy.set("layout.gap", 14));
    {
      g_autofd int lock = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
      assert(lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0);
      assert(!locker.save(locked));
      assert(busy.find("layout.gap")->pending() && read(path) == saved);
    }
    assert(locker.save(locked));
    assert(toml::parse_file(path.string())["layout"]["gap"] == 14);

    const auto config = fs::path(g_getenv("XDG_CONFIG_HOME")) / "umbriel" / "config.toml";
    const auto original = read(config);
    fs::remove(path);
    fs::create_symlink(config, path);
    Model model;
    umbriel::Store store;
    auto& registry = model.registry;
    assert(!store.load(model));
    assert(registry.set("layout.gap", 10));
    assert(!store.save(model));
    assert(fs::is_symlink(path) && read(config) == original);
  }
} // namespace

int main(int argc, char** argv) {
  g_autofree char* home = g_dir_make_tmp("pollen-settings-XXXXXX", nullptr);
  if (!home
      || !g_setenv("XDG_CONFIG_HOME", (fs::path(home) / "config").c_str(), true)
      || !g_setenv("XDG_STATE_HOME", (fs::path(home) / "state").c_str(), true)) {
    return 1;
  }
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  const auto path = fs::path(home) / "state" / "pollen" / "umbriel.toml";
  if (argc == 3 && std::string_view(argv[1]) == "--write-sample") {
    writeSample(path, argv[2]);
    fs::remove_all(home);
    return 0;
  }
  assert(argc == 1);
  roundTrip(path);
  shortcuts(path);
  catalogRoundTrip(path);
  collections(path);
  outputs(path);
  preserveOtherSettings(path);
  independentChanges(path);
  conflictingChords(path);
  dependentChanges(path);
  rejectedChanges(path);
  fs::remove_all(home);
}
