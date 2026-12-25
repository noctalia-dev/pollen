#include "core/deferred_call.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "test_check.h"

#include <cerrno>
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
  fs::create_directory(home / "data");
  TEST_CHECK(::setenv("HOME", home.c_str(), 1) == 0);
  TEST_CHECK(::setenv("XDG_CONFIG_HOME", config.c_str(), 1) == 0);
  TEST_CHECK(::setenv("XDG_DATA_HOME", (home / "data").c_str(), 1) == 0);
  std::ofstream(config / "user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/Bureau\"\n";

  int changes = 0;
  DesktopFolder folder([&] { ++changes; });
  folder.configure(true, "pt-BR");
  fs::create_directory(desk);
  fs::create_directory(desk / "Z");
  std::ofstream(desk / ".hidden") << "hidden";
  std::ofstream(
      desk / "Game.desktop"
  ) << "# Keep this comment\n[Desktop "
       "Entry]\nType=Application\nName=Game\nName[pt_BR]=Jogo\nName[fr]=Jeu\nIcon=steam_icon_1234\n"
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
  const auto launcher = folder.files().back();
  TEST_CHECK(launcher.name == "Jogo" && launcher.canRename);
  TEST_CHECK(launcher.rename("../escape") == std::unexpected(EINVAL));
  TEST_CHECK(launcher.rename("") == std::unexpected(EINVAL));
  TEST_CHECK(launcher.rename(".desktop") == std::unexpected(EINVAL));
  fs::permissions(launcher.path, fs::perms::owner_read);
  TEST_CHECK(launcher.rename("Read only") == std::unexpected(EACCES));
  fs::permissions(launcher.path, fs::perms::owner_all);
  fs::create_hard_link(launcher.path, home / "Linked.desktop");
  TEST_CHECK(launcher.rename("Linked") == std::unexpected(EACCES));
  fs::remove(home / "Linked.desktop");
  fs::create_directory(desk / "Taken.desktop");
  TEST_CHECK(launcher.rename("Taken") == std::unexpected(EEXIST));
  TEST_CHECK(fs::is_directory(desk / "Taken.desktop"));
  fs::remove(desk / "Taken.desktop");
  std::ifstream original(launcher.path);
  const std::string before{std::istreambuf_iterator<char>(original), {}};
  TEST_CHECK(before.contains("Name=Game\n") && before.contains("Name[pt_BR]=Jogo\n"));
  TEST_CHECK(launcher.rename("Other") == desk / "Other.desktop");
  waitFor(folder, [&] {
    return folder.files().size() == 2
        && folder.files().back().path == desk / "Other.desktop"
        && folder.files().back().name == "Other";
  });
  const auto renamedApp = folder.files().back().application();
  TEST_CHECK(renamedApp && renamedApp->exec == app->exec && renamedApp->workingDir == app->workingDir);
  TEST_CHECK(!folder.files().back().icons.empty() && folder.files().back().icons.front() == "steam_icon_1234");
  std::ifstream saved(desk / "Other.desktop");
  const std::string contents{std::istreambuf_iterator<char>(saved), {}};
  TEST_CHECK(contents.contains("# Keep this comment"));
  TEST_CHECK(contents.contains("Name=Other\n"));
  TEST_CHECK(contents.contains("Name[pt_BR]=Other\n"));
  TEST_CHECK(contents.contains("Name[fr]=Jeu\n"));
  folder.configure(true, "en");
  waitFor(folder, [&] { return folder.files().back().nameLocale.empty(); });
  TEST_CHECK(folder.files().back().rename("Game.desktop") == desk / "Game.desktop");
  waitFor(folder, [&] {
    return folder.files().back().path == desk / "Game.desktop" && folder.files().back().name == "Game";
  });
  fs::create_symlink(desk / "Game.desktop", desk / "Link.desktop");
  waitFor(folder, [&] { return folder.files().size() == 3; });
  const auto link = folder.files().back();
  TEST_CHECK(link.path == desk / "Link.desktop" && !link.canRename);
  TEST_CHECK(link.rename("Other") == std::unexpected(EACCES));
  TEST_CHECK(fs::is_symlink(link.path) && fs::is_regular_file(desk / "Game.desktop"));
  // A blocked Trash must leave both the shortcut and its target intact.
  std::ofstream(home / "data/Trash") << "unavailable";
  TEST_CHECK(link.trash().has_value());
  TEST_CHECK(fs::is_symlink(link.path) && fs::is_regular_file(desk / "Game.desktop"));
  fs::remove(home / "data/Trash");
  TEST_CHECK(!link.trash());
  waitFor(folder, [&] { return folder.files().size() == 2; });
  TEST_CHECK(fs::is_symlink(home / "data/Trash/files/Link.desktop"));
  TEST_CHECK(fs::is_regular_file(desk / "Game.desktop"));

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

  std::ofstream(desk / "report.txt") << "first";
  waitFor(folder, [&] { return folder.files().size() == 2; });
  const auto report = folder.files().back();
  TEST_CHECK(report.rename("Z") == std::unexpected(EEXIST));
  TEST_CHECK(fs::is_directory(desk / "Z"));
  TEST_CHECK(report.rename("weekly report.txt") == desk / "weekly report.txt");
  std::ofstream(report.path) << "replacement";
  TEST_CHECK(report.rename("stale.txt") == std::unexpected(ESTALE));
  TEST_CHECK(report.trash().has_value());
  TEST_CHECK(fs::exists(report.path));
  waitFor(folder, [&] { return folder.files().size() == 3; });
  const auto renamed = folder.files().back();
  TEST_CHECK(renamed.name == "weekly report.txt");
  TEST_CHECK(!renamed.trash());
  waitFor(folder, [&] { return folder.files().size() == 2; });
  TEST_CHECK(fs::exists(home / "data/Trash/files/weekly report.txt"));

  std::ofstream(config / "user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/\"\n";
  waitFor(folder, [&] { return folder.files().empty(); });
  TEST_CHECK(changes > 0);
  folder.configure(false, "en");
  fs::remove_all(home);
}
