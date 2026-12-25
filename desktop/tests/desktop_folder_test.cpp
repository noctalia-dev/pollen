#include "core/deferred_call.h"
#include "shell/clipboard/clipboard_files.h"
#include "shell/desktop/icons/desktop_folder.h"
#include "test_check.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>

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

  void checkClipboardFiles() {
    using Files = ClipboardFiles;
    for (bool moving : {false, true}) {
      const Files original{{"/tmp/one file", "/tmp/#100%.txt", "/tmp/日本語"}, moving};
      const auto uris = original.encode(Files::uriList);
      const auto gnome = original.encode(Files::gnome);
      TEST_CHECK(uris && uris->starts_with("file:///tmp/one%20file\r\nfile:///tmp/%23100%25.txt\r\n"));
      TEST_CHECK(gnome && gnome->starts_with(moving ? "cut\n" : "copy\n"));
      TEST_CHECK(original.encode(Files::kdeCut) == (moving ? "1" : "0"));
      const auto decoded = Files::parse(Files::gnome, *gnome);
      TEST_CHECK(decoded && decoded->cut == moving && decoded->paths == original.paths);
      const auto list = Files::parse(Files::uriList, *uris);
      TEST_CHECK(list && !list->cut && list->paths == original.paths);
    }
    TEST_CHECK(!Files{}.encode(Files::uriList));
    TEST_CHECK(!Files{{"relative"}}.encode(Files::gnome));
    TEST_CHECK(Files::preferred({"text/plain", Files::uriList, Files::kdeCut}) == Files::kdeCut);
    TEST_CHECK(Files::preferred({Files::uriList, Files::kdeCut, Files::gnome}) == Files::gnome);
    TEST_CHECK(Files::preferred({"text/plain", "image/png"}).empty());
    const auto copy = Files::parse(Files::uriList, "# list\r\nfile:///tmp/one%20file\r\nfile:///tmp/directory/\r\n");
    TEST_CHECK(copy && !copy->cut && copy->paths == std::vector<fs::path>{"/tmp/one file", "/tmp/directory"});
    const auto kde = Files::parse(Files::uriList, "file://localhost/tmp/a\r\n", true);
    TEST_CHECK(kde && kde->cut && kde->paths.front() == "/tmp/a");
    const auto cut = Files::parse(Files::gnome, "cut\nfile:///tmp/a\nfile:///tmp/a");
    TEST_CHECK(cut && cut->cut && cut->paths.size() == 1);
    TEST_CHECK(!Files::parse(Files::gnome, "move\nfile:///tmp/a"));
    TEST_CHECK(!Files::parse(Files::gnome, "copy\nfile:///tmp/a\nhttps://example.org/"));
    TEST_CHECK(!Files::parse(Files::uriList, "file://remote/tmp/file"));
    TEST_CHECK(!Files::parse(Files::uriList, "file:///tmp/bad%00name"));
    TEST_CHECK(!Files::parse(Files::uriList, std::string_view("file:///tmp/a\0b", 15)));
    TEST_CHECK(!Files::parse(Files::uriList, "file:///tmp/\xff"));
    TEST_CHECK(!Files::parse(Files::uriList, "file:///tmp/../foo"));
    TEST_CHECK(!Files::parse(Files::uriList, "file:///"));
    TEST_CHECK(!Files::parse("text/plain", "file:///tmp/foo"));
  }

  void checkCreation(const fs::path& home, const fs::path& desk) {
    TEST_CHECK(DesktopFolder::createFolder("../escape") == std::unexpected(EINVAL));
    TEST_CHECK(DesktopFolder::createFolder("") == std::unexpected(EINVAL));
    TEST_CHECK(DesktopFolder::createFolder("New Folder") == desk / "New Folder");
    TEST_CHECK(DesktopFolder::createFolder("New Folder") == std::unexpected(EEXIST));
    TEST_CHECK(fs::is_directory(desk / "New Folder"));
    const auto source = home / "Project.v1";
    fs::create_directories(source / "nested");
    std::ofstream(source / "nested/report.txt") << "hello";
    fs::create_symlink("nested/report.txt", source / "shortcut");
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Copy) == desk / "Project.v1");
    TEST_CHECK(fs::is_symlink(desk / "Project.v1/shortcut"));
    TEST_CHECK(fs::file_size(desk / "Project.v1/nested/report.txt") == 5);
    TEST_CHECK(
        fs::last_write_time(desk / "Project.v1/nested/report.txt") == fs::last_write_time(source / "nested/report.txt")
    );
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Copy) == desk / "Project.v1 (2)");
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Move) == std::unexpected(EEXIST));
    TEST_CHECK(fs::exists(source / "nested/report.txt"));
    TEST_CHECK(DesktopFolder::paste(source / "nested/report.txt", FileTransferAction::Copy) == desk / "report.txt");
    TEST_CHECK(DesktopFolder::paste(source / "nested/report.txt", FileTransferAction::Copy) == desk / "report (2).txt");
    TEST_CHECK(DesktopFolder::paste(source / "nested/report.txt", FileTransferAction::Move) == std::unexpected(EEXIST));
    TEST_CHECK(DesktopFolder::paste(source / "nested", FileTransferAction::Move) == desk / "nested");
    TEST_CHECK(!fs::exists(source / "nested") && fs::file_size(desk / "nested/report.txt") == 5);
    TEST_CHECK(DesktopFolder::paste(home, FileTransferAction::Copy) == std::unexpected(EINVAL));
    TEST_CHECK(DesktopFolder::paste(desk, FileTransferAction::Copy) == std::unexpected(EINVAL));
    const auto untrusted = home / "shared.desktop";
    std::ofstream(untrusted) << "[Desktop Entry]\nType=Application\nName=Shared\nExec=sample\n";
    fs::permissions(untrusted, fs::perms::owner_all | fs::perms::group_write);
    TEST_CHECK(DesktopFolder::paste(untrusted, FileTransferAction::Copy) == desk / "shared.desktop");
    TEST_CHECK((fs::status(desk / "shared.desktop").permissions() & fs::perms::owner_exec) == fs::perms::none);
    TEST_CHECK(::mkfifo((source / "pipe").c_str(), 0600) == 0);
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Copy) == std::unexpected(ENOTSUP));
    TEST_CHECK(!fs::exists(desk / "Project.v1 (3)"));
    // Linking a project must not walk its tree, even if a build left a named pipe inside.
    const auto link = desk / "Project.v1 (3)";
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Link) == link);
    TEST_CHECK(fs::read_symlink(link) == source);
    TEST_CHECK(fs::is_fifo(link / "pipe"));
    TEST_CHECK(DesktopFolder::paste(source / "pipe", FileTransferAction::Link) == std::unexpected(ENOTSUP));
    TEST_CHECK(DesktopFolder::paste(source / "missing", FileTransferAction::Link) == std::unexpected(ENOENT));
    const auto report = desk / "nested/report.txt";
    TEST_CHECK(DesktopFolder::paste(report, FileTransferAction::Link) == desk / "report (3).txt");
    TEST_CHECK(fs::read_symlink(desk / "report (3).txt") == report);
    for (const auto& file : fs::directory_iterator(desk)) {
      TEST_CHECK(!file.path().filename().native().starts_with(".pollen-paste-"));
    }
    TEST_CHECK(!fs::exists(home / "escape"));
  }

  void checkShortcuts(const fs::path& home, DesktopFolder& folder) {
    const auto source = home / "data/applications/Sample.desktop";
    fs::create_directories(source.parent_path());
    const std::string contents =
        "# Preserve metadata\n[Desktop Entry]\nType=Application\nName=Sample\nName[fr]=Exemple\n"
        "Icon=sample\nExec=sample %U\nActions=New;\n[Desktop Action New]\nName=New window\nExec=sample --new\n";
    const auto installed = home / "package.desktop";
    std::ofstream(installed) << contents;
    fs::permissions(installed, fs::perms::owner_read);
    fs::create_symlink(installed, source);

    // A disabled XDG directory must not create launchers in HOME, even with icons hidden.
    TEST_CHECK(DesktopFolder::addShortcut(source) == std::unexpected(ENXIO));
    TEST_CHECK(DesktopFolder::createFolder("Disabled") == std::unexpected(ENXIO));
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Move) == std::unexpected(ENXIO));
    TEST_CHECK(DesktopFolder::paste(source, FileTransferAction::Link) == std::unexpected(ENXIO));
    TEST_CHECK(!fs::exists(home / source.filename()));
    std::ofstream(home / ".config/user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/New Desktop\"\n";
    const auto desk = home / "New Desktop";
    const auto first = desk / source.filename();
    TEST_CHECK(DesktopFolder::addShortcut(source) == first);
    TEST_CHECK(!fs::is_symlink(first) && !fs::equivalent(first, installed));
    TEST_CHECK(fs::status(first).permissions() == fs::perms::owner_all);
    TEST_CHECK(fs::status(installed).permissions() == fs::perms::owner_read);
    std::ifstream copy(first);
    TEST_CHECK(std::string(std::istreambuf_iterator<char>(copy), {}) == contents);
    TEST_CHECK(folder.files().empty());

    folder.configure(true, "fr");
    waitFor(folder, [&] { return folder.files().size() == 1; });
    const auto shortcut = folder.files().front();
    TEST_CHECK(shortcut.canRename && shortcut.name == "Exemple");
    TEST_CHECK(shortcut.isAppShortcut());
    const auto app = shortcut.application();
    TEST_CHECK(app && app->exec == "sample %U" && app->id == "Sample");
    TEST_CHECK(DesktopFolder::addShortcut(source) == desk / "Sample (2).desktop");
    waitFor(folder, [&] { return folder.files().size() == 2; });
    TEST_CHECK(folder.files().back().application().has_value());
    TEST_CHECK(std::ranges::all_of(folder.files(), &DesktopFile::isAppShortcut));
    fs::create_symlink(home / "missing", desk / "Sample (3).desktop");
    TEST_CHECK(DesktopFolder::addShortcut(source) == desk / "Sample (4).desktop");
    TEST_CHECK(fs::is_symlink(desk / "Sample (3).desktop") && !fs::exists(home / "missing"));
    TEST_CHECK(shortcut.rename("My shortcut") == desk / "My shortcut.desktop");
    waitFor(folder, [&] {
      return std::ranges::any_of(folder.files(), [](const auto& file) {
        return file.name == "My shortcut" && file.isAppShortcut();
      });
    });
    // A standalone launcher can have the same filename as an installed app.
    std::ofstream(first) << "[Desktop Entry]\nType=Application\nName=Sample\nIcon=sample\nExec=sample --custom\n";
    waitFor(folder, [&] { return std::ranges::contains(folder.files(), first, &DesktopFile::path); });
    const auto custom = std::ranges::find(folder.files(), first, &DesktopFile::path);
    TEST_CHECK(!custom->isAppShortcut());
    fs::remove(first);
    std::ifstream original(installed);
    TEST_CHECK(std::string(std::istreambuf_iterator<char>(original), {}) == contents);
    folder.configure(false, "fr");

    fs::permissions(installed, fs::perms::owner_all | fs::perms::group_write);
    TEST_CHECK(DesktopFolder::addShortcut(source) == std::unexpected(EACCES));
    fs::permissions(installed, fs::perms::owner_all);
    std::ofstream(installed) << "[Desktop Entry]\nType=Link\nName=Link\nExec=sample\n";
    TEST_CHECK(DesktopFolder::addShortcut(source) == std::unexpected(EINVAL));
    std::ofstream(installed) << "[Desktop Entry]\nType=Application\nName=Sample\n";
    TEST_CHECK(DesktopFolder::addShortcut(source) == std::unexpected(EINVAL));
    TEST_CHECK(!fs::exists(first));
    fs::remove(source);
    checkDesktopEntryReload();
    TEST_CHECK(!shortcut.isAppShortcut());
    checkCreation(home, desk);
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

  const auto project = home / "Project";
  fs::create_directory(project);
  std::ofstream(project / "keep") << "hello";
  TEST_CHECK(DesktopFolder::paste(project, FileTransferAction::Link) == desk / "Project");
  waitFor(folder, [&] { return folder.files().size() == 3; });
  const auto folderLink = std::ranges::find(folder.files(), desk / "Project", &DesktopFile::path);
  TEST_CHECK(folderLink != folder.files().end() && folderLink->symlink && folderLink->directory);
  TEST_CHECK(!folderLink->trash());
  waitFor(folder, [&] { return folder.files().size() == 2; });
  TEST_CHECK(fs::is_symlink(home / "data/Trash/files/Project"));
  TEST_CHECK(fs::file_size(project / "keep") == 5);

  std::ofstream(config / "user-dirs.dirs") << "XDG_DESKTOP_DIR=\"$HOME/\"\n";
  waitFor(folder, [&] { return folder.files().empty(); });
  TEST_CHECK(changes > 0);
  folder.configure(false, "en");
  checkShortcuts(home, folder);
  checkClipboardFiles();
  fs::remove_all(home);
}
