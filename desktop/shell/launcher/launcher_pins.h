#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct LauncherResult;

// Applies the configured pinned applications (`pinned`, in order) to launcher results.
namespace launcher_pins {

  // Marks the pinned applications among the results. Returns whether any pin resolves, counting placeholders for
  // uninstalled apps unless `launchableOnly`.
  bool mark(std::vector<LauncherResult>& results, const std::vector<std::string>& pinned, bool launchableOnly);
  // Puts pinned applications first in pin order, or with `scoreFirst` uses that order only between equal scores.
  void sort(std::vector<LauncherResult>& results, const std::vector<std::string>& pinned, bool scoreFirst);
  // The pins with one application moved to another's place, both given by desktop entry path. Empty when nothing moves.
  std::optional<std::vector<std::string>>
  reordered(std::vector<std::string> pinned, std::string_view sourcePath, std::string_view targetPath);

} // namespace launcher_pins
