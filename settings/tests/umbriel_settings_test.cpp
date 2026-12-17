#include "catalog.h"
#include "core/application_identity.h"
#include "i18n/i18n.h"
#include "umbriel_settings.h"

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
    auto& registry = model.registry;
    assert(loadUmbrielSettings(registry));
    Binding binding;
    binding.trigger = "Ctrl+Alt+F12";
    binding.action = "window-close";
    assert(model.bindings.save(binding));
    assert(saveUmbrielSettings(registry));
    assert(!fs::exists(path.parent_path()));

    assert(model.set(setting("layout.gap"), 14));
    assert(model.set(setting("layout.mode"), std::string("Dwindle")));
    assert(model.set(setting("input.mouse.sensitivity"), -30));
    assert(model.set(setting("input.mouse.natural_scroll"), false));
    assert(model.set(setting("animation.duration_ms"), 450));
    assert(saveUmbrielSettings(registry));
    assert(!fs::exists(path.parent_path() / "config.toml"));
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
    assert(loadUmbrielSettings(reopened.registry));
    assert(reopened.get("layout.gap") == Value{14});
    assert(reopened.get("layout.mode") == Value{"Dwindle"});
    assert(reopened.get("input.mouse.sensitivity") == Value{-30});
    assert(reopened.changedCount() == 5);
    assert(reopened.registry.reset("layout.gap"));
    assert(reopened.get("layout.gap") == Value{73});
    assert(saveUmbrielSettings(reopened.registry));
    auto updated = toml::parse_file(path.string());
    assert(!updated["layout"]["gap"] && updated["layout"]["mode"] == "dwindle");
    assert(reopened.resetPage("layout"));
    assert(saveUmbrielSettings(reopened.registry));
    assert(!toml::parse_file(path.string()).contains("layout"));
    assert(reopened.resetPage("pointer") && reopened.resetPage("effects"));
    assert(saveUmbrielSettings(reopened.registry));
    assert(toml::parse_file(path.string()).empty());
  }

  void preserveOtherSettings(const fs::path& path) {
    const auto config = path.parent_path() / "config.toml";
    const std::string handWritten = "# Keep this comment\n[layout]\ngap = 22\n";
    std::ofstream(config) << handWritten;
    const std::string source = "[layout]\ngap = 16\n[input.mouse]\nsensitivity = 0.1234\n"
                               "[keybinds]\n'Mod+Q' = 'window-close'\n[[window_rule]]\nopacity = 0.75\n";
    std::ofstream(path) << source;
    Model first, second;
    assert(loadUmbrielSettings(first.registry) && loadUmbrielSettings(second.registry));
    assert(saveUmbrielSettings(first.registry) && read(path) == source);
    assert(first.set(setting("layout.gap"), 20));
    assert(saveUmbrielSettings(first.registry));
    assert(second.set(setting("animation.duration_ms"), 150));
    assert(saveUmbrielSettings(second.registry));
    const auto saved = read(path);
    const auto doc = toml::parse(saved);
    assert(doc["layout"]["gap"] == 20 && doc["animation"]["duration_ms"] == 150);
    assert(doc["input"]["mouse"]["sensitivity"] == 0.1234);
    assert(doc["keybinds"]["Mod+Q"] == "window-close");
    assert(doc["window_rule"][0]["opacity"] == 0.75);
    assert(second.set(setting("layout.gap"), 24));
    assert(second.set(setting("animation.duration_ms"), 300));
    assert(!saveUmbrielSettings(second.registry));
    assert(second.registry.find("layout.gap")->pending() && second.registry.find("animation.duration_ms")->pending());
    assert(read(path) == saved && read(config) == handWritten);
  }

  void rejectedChanges(const fs::path& path) {
    for (const std::string bad :
         {"[layout", "layout = 7", "layout.gap = true", "layout.gap = 501", "layout.gap = 4294967300",
          "layout.mode = 'invalid'", "layout.gap = 12\ninput.mouse.sensitivity = nan"}) {
      std::ofstream(path) << bad;
      SettingsRegistry registry;
      assert(registry.load("layout.gap", 30, {}));
      assert(!loadUmbrielSettings(registry));
      assert(registry.find("layout.gap")->displayed == Value{30});
      assert(registry.set("layout.gap", 10));
      assert(!saveUmbrielSettings(registry));
      assert(registry.find("layout.gap")->pending() && read(path) == bad);
      std::ofstream(path) << "";
      assert(saveUmbrielSettings(registry));
      assert(!registry.find("layout.gap")->pending());
    }

    const auto saved = read(path);
    SettingsRegistry busy;
    assert(loadUmbrielSettings(busy) && busy.set("layout.gap", 14));
    {
      g_autofd int lock = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
      assert(lock >= 0 && flock(lock, LOCK_EX | LOCK_NB) == 0);
      assert(!saveUmbrielSettings(busy));
      assert(busy.find("layout.gap")->pending() && read(path) == saved);
    }
    assert(saveUmbrielSettings(busy));
    assert(toml::parse_file(path.string())["layout"]["gap"] == 14);

    const auto config = path.parent_path() / "config.toml";
    const auto original = read(config);
    fs::remove(path);
    fs::create_symlink(config, path);
    SettingsRegistry registry;
    assert(!loadUmbrielSettings(registry));
    assert(registry.set("layout.gap", 10));
    assert(!saveUmbrielSettings(registry));
    assert(fs::is_symlink(path) && read(config) == original);
  }
} // namespace

int main() {
  g_autofree char* home = g_dir_make_tmp("pollen-settings-XXXXXX", nullptr);
  if (!home || !g_setenv("XDG_CONFIG_HOME", home, true)) {
    return 1;
  }
  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  const auto path = fs::path(home) / "umbriel" / "settings.toml";
  roundTrip(path);
  preserveOtherSettings(path);
  rejectedChanges(path);
  fs::remove_all(home);
}
