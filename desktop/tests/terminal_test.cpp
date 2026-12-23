#include "system/process/process.h"
#include "system/terminal_launch.h"
#include "test_check.h"
#include "util/string_utils.h"

#include <filesystem>
#include <fstream>
#include <glib.h>

namespace {
  namespace fs = std::filesystem;

  void install(const fs::path& dir, std::string_view name, std::string_view category) {
    std::ofstream out(dir / (std::string(name) + ".desktop"));
    out
        << "[Desktop Entry]\nType=Application\nName="
        << name
        << "\nExec="
        << name
        << " --window\nCategories=System;"
        << category
        << ";\nX-TerminalArgExec=--run\n";
    out.close();
    TEST_CHECK(out.good());
  }

  std::string read(const fs::path& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), {}};
  }
} // namespace

int main() {
  using namespace terminal_launch;
  g_autofree char* home = g_dir_make_tmp("pollen-terminal-XXXXXX", nullptr);
  TEST_CHECK(home);
  const fs::path root(home);
  for (const auto* key :
       {"HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
        "XDG_DATA_DIRS", "XDG_CONFIG_DIRS"}) {
    const auto path = root / key;
    fs::create_directory(path);
    TEST_CHECK(g_setenv(key, path.c_str(), true));
  }
  g_unsetenv("TERMINAL");
  TEST_CHECK(g_setenv("XDG_CURRENT_DESKTOP", "Pollen", true));
  const auto entries = root / "XDG_DATA_HOME" / "applications";
  fs::create_directory(entries);
  const auto bin = root / "bin";
  fs::create_directory(bin);
  for (const auto* program : {"first", "second", "editor"}) {
    fs::create_symlink("/proc/self/exe", bin / program);
  }
  install(entries, "first", "TerminalEmulator");
  install(entries, "second", "TerminalEmulator");
  install(entries, "editor", "TextEditor");
  install(entries, "uninstalled", "TerminalEmulator");
  const auto path = bin.string() + ":" + g_getenv("PATH");
  TEST_CHECK(g_setenv("PATH", path.c_str(), true));
  const auto prefs = root / "XDG_CONFIG_HOME" / "xdg-terminals.list";
  TEST_CHECK(preferred().empty());
  TEST_CHECK(!setPreferred("editor.desktop"));
  TEST_CHECK(!setPreferred("missing.desktop"));
  TEST_CHECK(!setPreferred("uninstalled.desktop"));
  TEST_CHECK(!setPreferred("first.desktop\nsecond.desktop"));
  TEST_CHECK(!fs::exists(prefs));
  TEST_CHECK(setPreferred("first.desktop"));
  TEST_CHECK(preferred() == "first.desktop");
  const std::string original = "# fallbacks\n/disable_cache\nfirst.desktop\nsecond.desktop:NewWindow\n";
  std::ofstream(prefs) << original << "second.desktop\n";
  TEST_CHECK(setPreferred("second.desktop"));
  TEST_CHECK(preferred() == "second.desktop");
  TEST_CHECK(read(prefs) == "second.desktop\n" + original);
  if (process::commandExists("xdg-terminal-exec")) {
    auto result = process::runSyncWithTimeout({"xdg-terminal-exec", "--print-id"}, std::chrono::seconds(3));
    TEST_CHECK(result && StringUtils::trimView(result.out) == "second.desktop");
  }
  const auto scoped = prefs.parent_path() / "pollen-xdg-terminals.list";
  std::ofstream(scoped) << "missing.desktop\nsecond.desktop\n";
  TEST_CHECK(setPreferred("first.desktop"));
  TEST_CHECK(preferred() == "first.desktop");
  TEST_CHECK(read(prefs) == "second.desktop\n" + original);
  TEST_CHECK(read(scoped) == "first.desktop\nmissing.desktop\nsecond.desktop\n");

  TEST_CHECK(g_setenv("PATH", bin.c_str(), true));
  auto args = prepareCommand("echo test");
  TEST_CHECK(args && *args == std::vector<std::string>{"first", "--window", "--run", "sh", "-lc", "echo test"});
  fs::create_symlink("/proc/self/exe", bin / "xdg-terminal-exec");
  args = prepareCommand("echo test");
  TEST_CHECK(args && *args == std::vector<std::string>{"xdg-terminal-exec", "--", "sh", "-lc", "echo test"});
  TEST_CHECK(g_setenv("TERMINAL", "second", true));
  args = prepareCommand("echo test");
  TEST_CHECK(args && args->front() == "second");
  TEST_CHECK(!prepareCommand("echo test", {.useSystemTerminalDiscovery = false}));
  fs::remove_all(root);
}
