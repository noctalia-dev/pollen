#include "core/deferred_call.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "test_check.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
  namespace fs = std::filesystem;
  using namespace std::chrono_literals;

  void waitFor(DesktopFolder& folder, auto ready) {
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (!ready()) {
      TEST_CHECK(std::chrono::steady_clock::now() < deadline);
      std::vector<pollfd> fds{{.fd = DeferredCall::wakeFd(), .events = POLLIN}};
      const auto offset = folder.addPollFds(fds);
      TEST_CHECK(::poll(fds.data(), fds.size(), 10) >= 0);
      folder.dispatch(fds, offset);
      TimerManager::instance().tick();
      DeferredCall::drainWakeFd();
      for (auto& callback : DeferredCall::takePending()) {
        callback();
      }
    }
  }
} // namespace

int main() {
  auto pattern = (fs::temp_directory_path() / "pollen-desktop-folder-XXXXXX").string();
  TEST_CHECK(::mkdtemp(pattern.data()));
  const fs::path home = pattern;
  const auto config = home / ".config";
  const auto desk = home / "Bureau";
  fs::create_directory(config);
  TEST_CHECK(::setenv("HOME", home.c_str(), 1) == 0);
  TEST_CHECK(::setenv("XDG_CONFIG_HOME", config.c_str(), 1) == 0);
  std::ofstream(config / "user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/Bureau\"\n";

  int changes = 0;
  DesktopFolder folder([&] { ++changes; });
  folder.configure(true, "pt-BR");
  fs::create_directory(desk);
  fs::create_directory(desk / "Z");
  std::ofstream(desk / ".hidden") << "hidden";
  std::ofstream(
      desk / "Game.desktop"
  ) << "[Desktop Entry]\nType=Application\nName=Game\nName[pt_BR]=Jogo\nIcon=steam_icon_1234\n"
       "Exec=steam steam://rungameid/1234\nTerminal=false\nPath=/tmp\n";
  waitFor(folder, [&] { return folder.files().size() == 2; });
  TEST_CHECK(folder.files().front().directory && folder.files().front().name == "Z");
  const auto& game = folder.files().back();
  TEST_CHECK(game.isLauncher() && game.name == "Jogo");
  TEST_CHECK(!game.icons.empty() && game.icons.front() == "steam_icon_1234");
  TEST_CHECK(!game.application());
  fs::permissions(game.path, fs::perms::owner_all);
  const auto app = game.application();
  TEST_CHECK(app && app->name == "Jogo" && app->id == "Game");
  TEST_CHECK(app->exec == "steam steam://rungameid/1234" && !app->terminal && app->workingDir == "/tmp");
  fs::permissions(game.path, fs::perms::group_write, fs::perm_options::add);
  TEST_CHECK(!game.application());
  fs::permissions(game.path, fs::perms::owner_all);
  folder.configure(true, "en");
  waitFor(folder, [&] { return folder.files().back().name == "Game"; });

  std::ofstream(desk / "Game.desktop", std::ios::app) << "Hidden=true\n";
  TEST_CHECK(!folder.files().back().application());
  std::ofstream(desk / "Game.desktop") << "[Desktop Entry]\nType=Link\nName=Game\nExec=steam\n";
  TEST_CHECK(!folder.files().back().application());

  const auto icon = home / "game.svg";
  std::ofstream(icon) << "<svg/>";
  std::ofstream(desk / "Game.desktop") << "[Desktop Entry]\nIcon=" << icon.string() << '\n';
  waitFor(folder, [&] {
    const auto& icons = folder.files().back().icons;
    return !icons.empty() && icons.front() == icon;
  });
  TEST_CHECK(!folder.files().back().application());
  fs::rename(desk / "Game.desktop", desk / "Other.desktop");
  waitFor(folder, [&] { return folder.files().back().name == "Other"; });
  fs::remove(desk / "Other.desktop");
  waitFor(folder, [&] { return folder.files().size() == 1; });

  std::ofstream(config / "user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/\"\n";
  waitFor(folder, [&] { return folder.files().empty(); });
  TEST_CHECK(changes > 0);
  folder.configure(false, "en");
  fs::remove_all(home);
}
