#include "event_loop/glib_poll_source.h"
#include "fs/gio_ptr.h"
#include "icons/icon_resolver.h"
#include "icons/icon_theme_poll_source.h"
#include "imaging/pixbuf_image_decoder.h"
#include "system/icon_preferences.h"
#include "tests/test_check.h"
#include "thumbnails/file_icon_cache.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <print>
#include <source_location>
#include <string_view>

namespace {
  namespace fs = std::filesystem;

  class Pump {
  public:
    IconThemePollSource watcher;

    void until(const std::function<bool()>& done, const std::source_location where = std::source_location::current()) {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
      while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) {
          std::println(stderr, "icon theme wait timed out at {}:{}", where.file_name(), where.line());
          TEST_CHECK(false);
        }
        std::vector<pollfd> fds;
        const auto glibStart = m_glib.addPollFds(fds);
        const auto iconStart = watcher.addPollFds(fds);
        const int timeout = m_glib.pollTimeoutMs();
        TEST_CHECK(::poll(fds.data(), fds.size(), std::min(timeout < 0 ? 20 : timeout, watcher.pollTimeoutMs())) >= 0);
        m_glib.dispatch(fds, glibStart);
        watcher.dispatch(fds, iconStart);
      }
    }

  private:
    GlibPollSource m_glib;
  };

  void writeColor(const fs::path& path, const std::string& color) {
    std::ofstream(path)
        << "<svg xmlns='http://www.w3.org/2000/svg' width='48' height='48'>"
           "<path fill='"
        << color
        << "' d='M0 0h48v48H0z'/></svg>";
  }

  void run(const fs::path& root, std::string_view mode) {
    const luciole::GioPtr<GSettings> settings(luciole::createThemeSettings());
    TEST_CHECK((settings != nullptr) == (mode == "schema" || mode == "missing"));
    if (settings) {
      TEST_CHECK(g_settings_set_string(settings.get(), "icon-theme", mode == "missing" ? "Missing" : "Red"));
    }
    IconResolver::setThemeName(luciole::readIconTheme());
    Pump pump;
    pump.watcher.watchPreferences(luciole::iconPreferenceFiles(), luciole::readIconTheme);
    IconResolver resolver(true);
    const auto icons = root / "data/icons";
    const auto folder = [&](const char* theme) { return icons / theme / "scalable/places/folder.svg"; };
    TEST_CHECK(resolver.resolve("folder-only", 48) == icons / "Adwaita/scalable/places/folder-only.svg");
    if (mode == "none") {
      TEST_CHECK(IconResolver::activeThemeName().empty());
      TEST_CHECK(resolver.resolve("shared-probe", 48) == icons / "hicolor/scalable/places/shared-probe.svg");
      TEST_CHECK(resolver.resolve("folder", 48) == folder("Adwaita"));
      return;
    }
    const bool red = mode == "schema" || mode == "gtk4";
    TEST_CHECK(resolver.resolve("folder", 48) == folder(red ? "Red" : "Blue"));
    if (mode == "missing" || mode == "gtk4") {
      return;
    }

    luciole::FileIconCache cache;
    const luciole::FileIconSource source{.names = {"folder"}, .filePath = {}, .desktopFile = {}};
    bool changed = false;
    pump.watcher.setChangeCallback([&] {
      changed = true;
      cache.invalidate();
    });
    const auto waitForChange = [&](const std::source_location where = std::source_location::current()) {
      pump.until([&] { return changed; }, where);
      changed = false;
    };
    const auto load = [&](const luciole::FileIconSource& request) {
      const auto image = cache.request(request, 48);
      pump.until([&] { return image->ready; });
      return image->pixels;
    };
    auto pixels = load(source);
    TEST_CHECK(pixels && pixels->rgba[red ? 0 : 2] == 255);
    if (settings) {
      TEST_CHECK(g_settings_set_string(settings.get(), "icon-theme", "Blue"));
      // The memory backend updates GSettings but does not write a dconf database.
      std::ofstream(root / "config/dconf/user") << "changed";
    } else {
      for (int i = 0; i < 8; ++i) {
        std::ofstream(root / "config/gtk-3.0/settings.ini")
            << "[Settings]\ngtk-icon-theme-name="
            << (i % 2 == 0 ? "Blue" : "Red")
            << '\n';
      }
    }
    waitForChange();
    TEST_CHECK(resolver.resolve("folder", 48) == folder(red ? "Blue" : "Red"));
    pixels = load(source);
    TEST_CHECK(pixels && pixels->rgba[red ? 2 : 0] == 255);
    if (!settings) {
      return;
    }

    // Installing a new theme directory and swapping its logical link must also rearm the new target.
    const auto replacement = icons / "Blue-replacement";
    fs::create_directories(replacement / "scalable/places");
    fs::copy_file(icons / "Blue/index.theme", replacement / "index.theme");
    const auto artwork = replacement / "scalable/places/folder.svg";
    writeColor(artwork, "#ff00ff");
    fs::create_directory_symlink(replacement, icons / "next-Blue");
    fs::rename(icons / "next-Blue", icons / "Blue");
    waitForChange();
    pixels = load(source);
    TEST_CHECK(pixels && pixels->rgba[0] == 255 && pixels->rgba[2] == 255);
    for (const bool atomic : {false, true}) {
      const auto path = atomic ? artwork.parent_path() / "replacement.tmp" : artwork;
      writeColor(path, atomic ? "#0000ff" : "#00ff00");
      if (atomic) {
        fs::rename(path, artwork);
      }
      waitForChange();
      pixels = load(source);
      TEST_CHECK(pixels && pixels->rgba[atomic ? 2 : 1] == 255);
    }

    // A directory declared by the index may appear only after the first miss.
    std::ofstream(replacement / "index.theme")
        << "[Icon Theme]\nName=Replacement\nDirectories=scalable/places,future/nested\n"
           "[scalable/places]\nSize=48\nType=Scalable\n[future/nested]\nSize=48\nType=Scalable\n";
    waitForChange();
    const luciole::FileIconSource late{.names = {"late"}, .filePath = {}, .desktopFile = {}};
    TEST_CHECK(!load(late));
    fs::create_directories(replacement / "future/nested");
    writeColor(replacement / "future/nested/late.svg", "#00ff00");
    // Run the periodic content check directly instead of waiting a minute for the timer.
    TEST_CHECK(IconResolver::checkThemeChanged());
    cache.invalidate();
    pixels = load(late);
    TEST_CHECK(pixels && pixels->rgba[1] == 255);

    // Overflow must refresh an in-place edit whose own notification was dropped.
    int queueLimit = 0;
    std::ifstream("/proc/sys/fs/inotify/max_queued_events") >> queueLimit;
    if (queueLimit > 0 && queueLimit <= 65536) {
      const auto scratch = artwork.parent_path() / "burst.tmp";
      for (int i = 0; i < queueLimit / 3 + 32; ++i) {
        std::ofstream(scratch) << "x";
        fs::remove(scratch);
      }
      writeColor(artwork, "#ff00ff");
      waitForChange();
      pixels = load(source);
      TEST_CHECK(pixels && pixels->rgba[0] == 255 && pixels->rgba[2] == 255);
    } else {
      std::println("Inotify overflow fixture omitted: queue limit {} exceeds the bounded fixture", queueLimit);
    }
  }
} // namespace

int main(int argc, char* argv[]) {
  TEST_CHECK(argc == 3);
  luciole::installPixbufImageDecoder();
  run(argv[1], argv[2]);
}
