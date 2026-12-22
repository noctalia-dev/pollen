#include "core/deferred_call.h"
#include "core/files/xdg_data_dirs.h"
#include "icons/app_identity.h"
#include "icons/icon_resolver.h"
#include "icons/icon_theme_path_index.h"
#include "icons/status_icon.h"
#include "tests/test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <poll.h>
#include <string>
#include <thread>

namespace {
  namespace fs = std::filesystem;

  void checkEntryMatching() {
    const auto& entries = desktopEntries();
    const auto entry = app_identity::findDesktopEntry("EditorClass", entries);
    TEST_CHECK(entry && entry->id == "org.example.Editor");
    // The scan always includes /usr/share, so this name must not match an installed app.
    const auto shortId = app_identity::findDesktopEntry("qzx", entries);
    TEST_CHECK(shortId && shortId->id == "dev.example.Qzx");
    TEST_CHECK(!app_identity::findDesktopEntry("org.other.Player", entries));
    TEST_CHECK(!app_identity::findDesktopEntry("secret", entries));
    const auto game = app_identity::findDesktopEntry("steam_app_123", entries);
    TEST_CHECK(game && game->icon == "game");
    TEST_CHECK(!app_identity::findDesktopEntry("steam_app_12", entries));
  }

  void checkMetadata(IconResolver& resolver, const fs::path& apps) {
    const std::string_view fields[] = {"Editor helper", "/apps/org.example.Editor.desktop", "Game"};
    const auto entry = app_identity::findByMetadata(fields, desktopEntries());
    TEST_CHECK(entry && entry->icon == "editor");
    const std::string_view ambiguous[] = {"Player"};
    TEST_CHECK(!app_identity::findByMetadata(ambiguous, desktopEntries()));
    const DesktopEntry samples[] = {
        {.id = "org.kde.ark", .name = "Ark", .exec = "env THEME=dark \"/opt/KDE Tools/archiver\" %f"},
        {.id = "game", .name = "Portal", .icon = "portal"},
    };
    const std::string_view executable[] = {"archiver"};
    const auto byExec = app_identity::findByMetadata(executable, samples);
    TEST_CHECK(byExec && byExec->id == "org.kde.ark");
    for (const std::string_view term : {"dark hours", "Portal 2", "Portal II", "Portal Two", " "}) {
      TEST_CHECK(!app_identity::findByMetadata({&term, 1}, samples));
    }

    const auto names = app_identity::programIconNames({
        .name = "Missing - stream",
        .binary = "/usr/bin/BARE.desktop",
        .icon = "window",
    });
    const auto icon = resolver.resolveAppIcon({.desktopIcon = "", .fallbackNames = names, .fallbackIcon = {}}, 24);
    TEST_CHECK(icon.icon.path == apps / "bare.svg");
    TEST_CHECK(
        resolver.resolveAppIcon({.desktopIcon = "editor", .fallbackNames = names}, 24).icon.path == apps / "editor.svg"
    );
    TEST_CHECK(resolver.resolveAppIcon({.desktopIcon = "", .fallbackIcon = {}}, 24).empty());
  }

  void checkAppOrName(const fs::path& apps) {
    std::jthread worker([&] {
      IconResolver resolver;
      TEST_CHECK(resolver.resolveAppOrIconName("EditorClass", 32) == apps / "editor.svg");
      TEST_CHECK(resolver.resolveAppOrIconName("org.example.Editor.desktop", 32) == apps / "editor.svg");
      TEST_CHECK(resolver.resolveAppOrIconName("editor-nightly", 32) == apps / "editor-nightly.svg");
      TEST_CHECK(resolver.resolveAppOrIconName("qzx", 32) == apps / "editor.svg");
      TEST_CHECK(resolver.resolveAppOrIconName((apps / "bare.svg").string(), 32) == apps / "bare.svg");
      TEST_CHECK(resolver.resolveAppOrIconName("uninstalled", 32).empty());
    });
  }

  void checkImages(IconResolver& resolver, const fs::path& root, const fs::path& apps) {
    const auto avatar = root / "local avatar.png";
    std::ofstream(avatar) << "avatar";
    TEST_CHECK(resolver.resolveImage(avatar.string(), 32) == avatar);
    TEST_CHECK(resolver.resolveImage("file://localhost" + root.string() + "/local%20avatar.png", 32) == avatar);
    TEST_CHECK(resolver.resolveImage("file://" + avatar.string() + "%00suffix", 32).empty());
    TEST_CHECK(resolver.resolveImage("window", 32) == apps / "window.svg");
    TEST_CHECK(resolver.resolveImage("missing", 32).empty());
    constexpr std::string_view url = "https://example.invalid/avatar";
    fs::path destination;
    int requests = 0;
    const auto download = [&](const fs::path& path) {
      destination = path;
      ++requests;
    };
    TEST_CHECK(resolver.resolveImage(url, 32, {}, download).empty());
    TEST_CHECK(requests == 0);
    TEST_CHECK(resolver.resolveImage(url, 32, root, download).empty());
    TEST_CHECK(requests == 1 && destination.parent_path() == root);
    std::ofstream(destination).close();
    TEST_CHECK(resolver.resolveImage(url, 32, root).empty());
    std::ofstream(destination) << "cached";
    TEST_CHECK(resolver.resolveImage(url, 32, root, download) == destination);
    TEST_CHECK(resolver.resolveImage(url, 32, root) == destination);
    TEST_CHECK(requests == 1);
  }

  void checkStatusIcons(IconResolver& resolver, const fs::path& root, const fs::path& apps) {
    const std::string hints[] = {"EditorClass"};
    StatusIconRequest item{.name = "window", .appHints = hints};
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == apps / "window.svg");
    item.name = "bare";
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == apps / "bare.svg");
    item.type = TrayIconType::Desktop;
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == apps / "editor.svg");
    item.type = TrayIconType::Symbolic;
    const auto symbolic = resolver.resolveStatusIcon(item, 16, 32);
    TEST_CHECK(symbolic.symbolic && symbolic.path == apps / "editor-symbolic.svg");
    item.type = TrayIconType::Default;
    item.name = "electron";
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == apps / "editor.svg");
    item.hasPixmap = true;
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path.empty());
    TEST_CHECK(status_icons::buildThemePathIndex(apps).empty());
    TEST_CHECK(status_icons::isSystemIconRoot(root / ".icons/legacy"));
    TEST_CHECK(status_icons::isSystemIconRoot(root / "system/pixmaps"));

    const std::string privateTheme = (root / "indicator").string();
    const auto dir = fs::path(privateTheme) / "vendor/16x16/status/dark";
    fs::create_directories(dir);
    std::ofstream(dir / "window.svg") << "<svg/>";
    std::ofstream(dir / "window-1.svg") << "<svg/>";
    std::ofstream(dir / "custom_overlay.png") << "overlay";
    auto& store = status_icons::ThemePathIconStore::instance();
    bool indexed = false;
    const auto id = store.addListener([&] { indexed = true; });
    item.name = "window";
    item.themePath = privateTheme;
    struct pollfd wake{.fd = DeferredCall::wakeFd(), .events = POLLIN};
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == apps / "window.svg");
    TEST_CHECK(poll(&wake, 1, 5000) == 1);
    DeferredCall::drainWakeFd();
    for (auto& callback : DeferredCall::takePending()) {
      callback();
    }
    store.removeListener(id);
    TEST_CHECK(indexed);
    TEST_CHECK(resolver.resolveStatusIcon(item, 16, 32).path == dir / "window.svg");
    TEST_CHECK(resolver.resolveStatusOverlay(privateTheme, "custom-overlay", 32) == dir / "custom_overlay.png");
    TEST_CHECK(resolver.resolveStatusOverlay(privateTheme, "bare", 32) == apps / "bare.svg");
  }

  void checkSources(IconResolver& resolver, const fs::path& apps) {
    auto pixels = std::make_shared<ToplevelIconPixels>();
    pixels->width = 1;
    pixels->height = 1;
    pixels->rgba = {255, 0, 0, 255};
    AppIconRequest request{
        .appId = "EditorClass",
        .windowIcon = "window",
        .windowPixels = pixels,
    };
    const auto desktop = resolver.resolveAppIcon(request, 32);
    TEST_CHECK(desktop.icon.path == apps / "editor.svg" && !desktop.pixels);

    request.source = AppIconSource::WINDOW;
    const auto window = resolver.resolveAppIcon(request, 32);
    TEST_CHECK(window.icon.path == apps / "window.svg" && !window.pixels);
    request.windowIcon = "missing";
    const auto raw = resolver.resolveAppIcon(request, 32);
    TEST_CHECK(raw.icon.path.empty() && raw.pixels == pixels);
    request.windowPixels =
        std::make_shared<ToplevelIconPixels>(ToplevelIconPixels{.rgba = {1}, .width = 1, .height = 1});
    TEST_CHECK(resolver.resolveAppIcon(request, 32) == desktop);
    request.source = AppIconSource::DESKTOP;
    request.desktopIcon = "uninstalled";
    request.windowPixels = pixels;
    TEST_CHECK(resolver.resolveAppIcon(request, 32) == raw);
    request.windowIcon = "window";
    TEST_CHECK(resolver.resolveAppIcon(request, 32) == window);
    request.desktopIcon = "pinned";
    TEST_CHECK(resolver.resolveAppIcon(request, 32).icon.path == apps / "pinned.svg");
  }

  void checkFallbacks(IconResolver& resolver, const fs::path& theme, const fs::path& hicolor) {
    const auto apps = theme / "scalable/apps";
    const auto generic = hicolor / "application-x-executable.svg";
    const auto bundled = (apps / "bundled.svg").string();
    TEST_CHECK(resolver.resolveAppIcon({.appId = "unknown"}, 32).icon.path == generic);
    TEST_CHECK(resolver.resolveAppIcon({.appId = "unknown", .bundledIcon = bundled}, 32).icon.path == bundled);
    TEST_CHECK(resolver.resolveAppIcon({.appId = "bare", .bundledIcon = bundled}, 32).icon.path == apps / "bare.svg");
    TEST_CHECK(resolver.resolveAppIcon({.desktopIcon = bundled}, 32).icon.path == bundled);
    TEST_CHECK(resolver.resolveAppIcon({.appId = bundled, .windowIcon = bundled}, 32).icon.path == generic);
    TEST_CHECK(resolver.resolveAppIcon({.desktopIcon = "raster"}, 20).icon.path == theme / "32x32/apps/raster.png");
    TEST_CHECK(resolver.resolveAppIcon({.desktopIcon = "raster"}, 48).icon.path == theme / "64x64/apps/raster.png");
    const auto symbolic = resolver.resolveAppIcon({.appId = "EditorClass", .preferSymbolic = true}, 32);
    TEST_CHECK(symbolic.icon.symbolic && symbolic.icon.path == apps / "editor-symbolic.svg");

    IconResolver::setThemeName("hicolor");
    TEST_CHECK(resolver.resolveAppIcon({.appId = "EditorClass"}, 32).icon.path == hicolor / "editor.svg");
    const auto adwaita = theme.parent_path() / "Adwaita/scalable/apps";
    fs::create_directories(adwaita);
    std::ofstream(adwaita / "editor.svg") << "<svg/>";
    std::ofstream(adwaita / "folder.svg") << "<svg/>";
    IconResolver::invalidateThemeContent();
    TEST_CHECK(resolver.resolveAppIcon({.appId = "EditorClass"}, 32).icon.path == hicolor / "editor.svg");
    TEST_CHECK(resolver.resolveAppIcon({.desktopIcon = "folder"}, 32).icon.path == adwaita / "folder.svg");
    fs::remove(generic);
    IconResolver::invalidateThemeContent();
    TEST_CHECK(resolver.resolveAppIcon({}, 32).empty());
  }
} // namespace

int main() {
  std::string path = (fs::temp_directory_path() / "pollen-app-icon-XXXXXX").string();
  TEST_CHECK(::mkdtemp(path.data()) != nullptr);
  const fs::path root(path);
  TEST_CHECK(::setenv("HOME", path.c_str(), 1) == 0);
  TEST_CHECK(::setenv("XDG_DATA_HOME", path.c_str(), 1) == 0);
  const auto system = (root / "system").string();
  const auto search = system + "::" + path + ":" + system;
  TEST_CHECK(::setenv("XDG_DATA_DIRS", search.c_str(), 1) == 0);
  const std::vector<std::string> expected{path, system};
  TEST_CHECK(xdg_paths::dataDirs() == expected);

  const auto entries = root / "applications";
  const auto apps = root / "icons/Test/scalable/apps";
  const auto hicolor = root / "icons/hicolor/scalable/apps";
  for (const auto* size : {"16x16", "32x32", "64x64"}) {
    const auto raster = root / "icons/Test" / size / "apps";
    fs::create_directories(raster);
    std::ofstream(raster / "raster.png") << "lookup only";
  }
  fs::create_directories(entries);
  fs::create_directories(apps);
  fs::create_directories(hicolor);
  const auto writeEntry = [&](const std::string& id, const std::string& extra) {
    std::ofstream(entries / (id + ".desktop")) << "[Desktop Entry]\nType=Application\nName=" << id << "\n" << extra;
  };
  writeEntry("org.example.Editor", "Icon=editor\nStartupWMClass=EditorClass\n");
  writeEntry("dev.example.Qzx", "Icon=editor\n");
  writeEntry("org.first.Player", "Icon=editor\n");
  writeEntry("org.second.Player", "Icon=editor\n");
  writeEntry("secret", "NoDisplay=true\nIcon=editor\n");
  writeEntry("Game", "Icon=game\nExec=steam steam://rungameid/123\n");
  for (const auto* name : {"editor", "editor-nightly", "window", "bare", "pinned", "editor-symbolic", "bundled"}) {
    std::ofstream(apps / (std::string(name) + ".svg")) << "<svg/>";
  }
  std::ofstream(hicolor / "application-x-executable.svg") << "<svg/>";
  std::ofstream(hicolor / "editor.svg") << "<svg/>";

  IconResolver::setThemeName("Test");
  IconResolver resolver(true);
  checkEntryMatching();
  checkMetadata(resolver, apps);
  checkAppOrName(apps);
  checkImages(resolver, root, apps);
  checkStatusIcons(resolver, root, apps);
  checkSources(resolver, apps);
  checkFallbacks(resolver, root / "icons/Test", hicolor);
  fs::remove_all(root);
}
