#include "system/process.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

  constexpr std::chrono::milliseconds kProcessCommandLineCacheTtl{250};

  bool isSafeFlatpakAppId(std::string_view appId) {
    if (appId.empty() || appId.contains('/') || appId.contains('\\')) {
      return false;
    }
    return !appId.contains("..");
  }

  void appendFlatpakDataRoots(std::vector<std::filesystem::path>& roots) {
    const char* home = std::getenv("HOME");
    const char* xdgDataHome = std::getenv("XDG_DATA_HOME");
    if (xdgDataHome != nullptr && xdgDataHome[0] != '\0') {
      roots.emplace_back(xdgDataHome);
    } else if (home != nullptr && home[0] != '\0') {
      roots.emplace_back(std::filesystem::path(home) / ".local/share");
    }

    const char* xdgDataDirs = std::getenv("XDG_DATA_DIRS");
    std::string dirs = (xdgDataDirs != nullptr && xdgDataDirs[0] != '\0') ? xdgDataDirs : "/usr/local/share:/usr/share";
    std::stringstream ss(dirs);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
      if (!dir.empty()) {
        roots.emplace_back(dir);
      }
    }

    roots.emplace_back("/var/lib");
  }

  bool isProcPidName(std::string_view name) {
    if (name.empty()) {
      return false;
    }
    return std::ranges::all_of(name, [](char ch) { return ch >= '0' && ch <= '9'; });
  }

  std::string readProcCmdline(const std::filesystem::path& path) {
    std::ifstream file(path / "cmdline", std::ios::binary);
    if (!file) {
      return {};
    }

    std::string cmdline{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (cmdline.empty()) {
      return {};
    }

    for (char& ch : cmdline) {
      if (ch == '\0') {
        ch = ' ';
      }
    }
    while (!cmdline.empty() && cmdline.back() == ' ') {
      cmdline.pop_back();
    }
    if (cmdline.empty()) {
      return {};
    }

    return ' ' + cmdline + ' ';
  }

  std::vector<std::string> readProcessCommandLines() {
    std::vector<std::string> commandLines;
    std::error_code ec;
    for (const auto& entry :
         std::filesystem::directory_iterator("/proc", std::filesystem::directory_options::skip_permission_denied, ec)) {
      if (ec) {
        break;
      }
      if (!entry.is_directory(ec) || ec) {
        ec.clear();
        continue;
      }
      const auto name = entry.path().filename().string();
      if (!isProcPidName(name)) {
        continue;
      }
      auto cmdline = readProcCmdline(entry.path());
      if (!cmdline.empty()) {
        commandLines.push_back(std::move(cmdline));
      }
    }
    return commandLines;
  }

  struct ProcessCommandLineCache {
    std::chrono::steady_clock::time_point capturedAt;
    std::vector<std::string> commandLines;
  };

  ProcessCommandLineCache& processCommandLineCache() {
    static ProcessCommandLineCache cache;
    return cache;
  }

  std::mutex& processCommandLineCacheMutex() {
    static std::mutex mutex;
    return mutex;
  }

  std::vector<std::string> cachedProcessCommandLines() {
    std::scoped_lock lock(processCommandLineCacheMutex());
    auto& cache = processCommandLineCache();
    const auto now = std::chrono::steady_clock::now();
    if (cache.capturedAt.time_since_epoch().count() == 0 || now - cache.capturedAt >= kProcessCommandLineCacheTtl) {
      cache.commandLines = readProcessCommandLines();
      cache.capturedAt = now;
    }
    return cache.commandLines;
  }

  bool cachedProcessMatchesAny(std::initializer_list<std::string_view> needles) {
    const auto& commandLines = cachedProcessCommandLines();
    return std::ranges::any_of(commandLines, [needles](const auto& commandLine) {
      return std::ranges::any_of(needles, [&commandLine](std::string_view needle) {
        return commandLine.find(needle) != std::string::npos;
      });
    });
  }

} // namespace

namespace process {

  bool commandLineMatchesAll(const std::vector<std::string>& needles) {
    if (needles.empty()) {
      return false;
    }
    if (std::ranges::any_of(needles, [](const auto& needle) { return needle.empty(); })) {
      return false;
    }

    const auto& commandLines = cachedProcessCommandLines();
    return std::ranges::any_of(commandLines, [&needles](const auto& commandLine) {
      return std::ranges::all_of(needles, [&commandLine](const auto& needle) {
        return commandLine.find(needle) != std::string::npos;
      });
    });
  }

  bool desktopPortalAvailable() {
    const bool portal = cachedProcessMatchesAny({"xdg-desktop-portal "});
    if (!portal) {
      return false;
    }
    return cachedProcessMatchesAny(
        {"xdg-desktop-portal-wlr ", "xdg-desktop-portal-hyprland ", "xdg-desktop-portal-gnome ",
         "xdg-desktop-portal-kde ", "niri-screenshare "}
    );
  }

  bool flatpakAppInstalled(std::string_view appId) {
    if (!isSafeFlatpakAppId(appId)) {
      return false;
    }

    std::vector<std::filesystem::path> roots;
    appendFlatpakDataRoots(roots);

    std::error_code ec;
    const std::filesystem::path app(appId);
    for (const auto& root : roots) {
      if (std::filesystem::exists(root / "flatpak/app" / app, ec) && !ec) {
        return true;
      }
      ec.clear();
    }
    return false;
  }

} // namespace process
