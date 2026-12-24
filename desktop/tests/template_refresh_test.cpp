#include "app/shell_identity.h"
#include "config/config_service.h"
#include "net/http_client.h"
#include "test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/generator/palette_generator.h"
#include "theme/template_apply_service.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>

namespace {
  using namespace std::chrono_literals;
  namespace fs = std::filesystem;
  using namespace pollen::desktop::theme;

  std::string read(const fs::path& path) {
    std::ifstream in(path);
    std::string content;
    std::getline(in, content);
    return content;
  }

  void testAppearanceRefresh(const fs::path& dir) {
    std::ofstream(dir / "font.in") << "{{ font.family }}|{{ font.monospace }}|{{ font.size }}|{{ font.size_pt }}|{{ "
                                      "cursor.theme }}|{{ cursor.size }}";
    std::ofstream(dir / "icon.in") << "{{ icon_theme }}";
    std::ofstream(dir / "color.in") << "{{ colors.primary.default.hex }}";
    std::ofstream(dir / "config.toml") << R"(
      [shell]
      offline_mode = true
      icon_theme = "First"
      [shell.font]
      family = "Test Sans"
      monospace = "Test Mono"
      [theme.templates.user.config]
      input_path = "color.in"
      post_hook = "printf '{{ config.shell.font.size }} ' >> $HOME/size-hooks"
      hook_async = false
      [theme.templates.user.font]
      index = 10
      input_path = "font.in"
      output_path = "font.out"
      pre_hook = "printf P >> $HOME/font-hooks"
      post_hook = "printf F >> $HOME/font-hooks"
      [theme.templates.user.icon]
      input_path = "icon.in"
      output_path_dynamic = "printf D >> $HOME/icon-hooks && echo icon.out"
      post_hook = "printf I >> $HOME/icon-hooks"
      [theme.templates.user.color]
      input_path = "color.in"
      output_path = "color.out"
      pre_hook = "printf C >> $HOME/color-hooks"
      [theme.templates.user.broken]
      input_path = "missing.in"
      output_path = "missing.out"
      [theme.templates.user.disabled]
      enabled = false
      input_path = "font.in"
      output_path = "disabled.out"
    )";
    ConfigService config;
    HttpClient http;
    TemplateApplyService service(config, http);
    const auto palette = expandBuiltinPalette(*findBuiltinPalette("Pollen"));
    const auto home = dir.parent_path();
    auto waitFor = [&](const char* marker, const char* text) {
      auto until = std::chrono::steady_clock::now() + 5s;
      while (read(home / marker) != text) {
        TEST_CHECK(std::chrono::steady_clock::now() < until);
        std::this_thread::sleep_for(10ms);
      }
    };
    service.apply(palette, "dark");
    waitFor("icon-hooks", "DI");
    waitFor("font-hooks", "PF");
    waitFor("size-hooks", "14 ");
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Test Mono|14|10.5|TestCursor|24");
    TEST_CHECK(read(dir / "icon.out") == "First");
    TEST_CHECK(read(dir / "color.out").starts_with('#'));
    const auto colorTime = fs::last_write_time(dir / "color.out");

    const auto set = [&](const nlohmann::json& changes) {
      TEST_CHECK(config.applyOverridesJson(changes, nullptr, false));
      service.apply(palette, "dark");
    };
    service.setHeld(true);
    set({{"shell.font.size", 15}});
    set({{"shell.font.size", 16}});
    set({{"shell.icon_theme", "Second"}});
    service.setHeld(false);
    waitFor("font-hooks", "PFPF");
    waitFor("icon-hooks", "DIDI");
    waitFor("size-hooks", "14 16 ");
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Test Mono|16|12|TestCursor|24");
    TEST_CHECK(read(dir / "icon.out") == "Second");

    set({{"shell.font.monospace", "Other Mono"}});
    waitFor("font-hooks", "PFPFPF");
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Other Mono|16|12|TestCursor|24");
    TEST_CHECK(read(home / "size-hooks") == "14 16 ");
    TEST_CHECK(read(home / "icon-hooks") == "DIDI");
    TEST_CHECK(read(home / "color-hooks") == "C");
    TEST_CHECK(!fs::exists(dir / "disabled.out"));

    // Manual apply still forces hooks, including those on unchanged outputs.
    service.apply(palette, "dark", true);
    waitFor("icon-hooks", "DIDIDI");
    waitFor("font-hooks", "PFPFPFPF");
    waitFor("size-hooks", "14 16 16 ");
    TEST_CHECK(read(home / "color-hooks") == "CC");
    TEST_CHECK(fs::last_write_time(dir / "color.out") == colorTime);
  }
} // namespace

int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  char temp[] = "/tmp/pollen-refresh-XXXXXX";
  TEST_CHECK(mkdtemp(temp));
  const fs::path root(temp);
  for (const auto* key :
       {"HOME", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME",
        "XDG_RUNTIME_DIR"}) {
    setenv(key, temp, 1);
  }
  unsetenv("UMBRIEL_SOCKET");
  unsetenv("WAYLAND_DISPLAY");
  setenv("XCURSOR_THEME", "TestCursor", 1);
  setenv("GSETTINGS_BACKEND", "memory", 1);
  auto path = fs::absolute(argv[1]).parent_path().string() + ":" + std::getenv("PATH");
  setenv("PATH", path.c_str(), 1);
  setApplicationIdentity(shellApplicationIdentity());
  fs::create_directories(root / "pollen");
  testAppearanceRefresh(root / "pollen");
  fs::remove_all(root);
}
