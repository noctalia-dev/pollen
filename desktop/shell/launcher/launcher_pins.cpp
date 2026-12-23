#include "shell/launcher/launcher_pins.h"

#include "icons/desktop_entry.h"
#include "launcher/launcher_provider.h"
#include "shell/launcher/launcher_providers.h"
#include "shell/pinned_apps.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace launcher_pins {

  bool mark(std::vector<LauncherResult>& results, const std::vector<std::string>& pinned, bool launchableOnly) {
    for (LauncherResult& result : results) {
      result.pinned = false;
    }
    if (pinned.empty()) {
      return false;
    }

    const auto entries = shell::pinned_apps::resolveEntries(pinned);
    for (LauncherResult& result : results) {
      result.pinned = result.providerId == LauncherProviders::kApplicationsId
          && std::ranges::contains(entries, result.desktopEntryPath, &DesktopEntry::path);
    }
    return launchableOnly ? std::ranges::any_of(entries, [](const DesktopEntry& entry) { return !entry.path.empty(); })
                          : !entries.empty();
  }

  void sort(std::vector<LauncherResult>& results, const std::vector<std::string>& pinned, bool scoreFirst) {
    if (pinned.empty()) {
      return;
    }

    const auto entries = shell::pinned_apps::resolveEntries(pinned);
    if (entries.empty()) {
      return;
    }

    std::vector<std::string> paths;
    paths.reserve(entries.size());
    for (const DesktopEntry& entry : entries) {
      if (!entry.path.empty()) {
        paths.push_back(entry.path);
      }
    }

    const auto rank = [&paths](const LauncherResult& result) {
      if (result.providerId != LauncherProviders::kApplicationsId) {
        return paths.size();
      }
      return static_cast<std::size_t>(std::ranges::find(paths, result.desktopEntryPath) - paths.begin());
    };
    std::ranges::stable_sort(results, [&rank, scoreFirst](const LauncherResult& a, const LauncherResult& b) {
      if (scoreFirst && a.score != b.score) {
        return a.score > b.score;
      }
      return rank(a) < rank(b);
    });
  }

  std::optional<std::vector<std::string>>
  reordered(std::vector<std::string> pinned, std::string_view sourcePath, std::string_view targetPath) {
    if (sourcePath.empty() || targetPath.empty()) {
      return std::nullopt;
    }

    const auto entries = shell::pinned_apps::resolveEntries(pinned);
    const auto source = std::ranges::find(entries, sourcePath, &DesktopEntry::path);
    const auto target = std::ranges::find(entries, targetPath, &DesktopEntry::path);
    if (source == entries.end() || target == entries.end() || source == target) {
      return std::nullopt;
    }

    const auto from = pinned.begin() + (source - entries.begin());
    const auto to = pinned.begin() + (target - entries.begin());
    if (from < to) {
      std::rotate(from, from + 1, to + 1);
    } else {
      std::rotate(to, from, from + 1);
    }
    return pinned;
  }

} // namespace launcher_pins
