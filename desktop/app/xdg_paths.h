#pragma once

#include <filesystem>
#include <optional>

namespace xdg_paths {

  std::optional<std::filesystem::path> cacheDir();
  std::optional<std::filesystem::path> notificationIconCacheDir();

} // namespace xdg_paths
