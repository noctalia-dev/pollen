#pragma once

#include <string>
#include <vector>

namespace xdg_paths {
  std::string dataHome();
  // User data first, followed by XDG_DATA_DIRS in search order.
  std::vector<std::string> dataDirs();
} // namespace xdg_paths
