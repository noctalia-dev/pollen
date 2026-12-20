#include "core/files/xdg_data_dirs.h"

#include "util/string_utils.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace xdg_paths {
  std::string dataHome() {
    if (const char* configured = std::getenv("XDG_DATA_HOME"); configured && *configured) {
      return configured;
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
      return std::string(home) + "/.local/share";
    }
    return {};
  }

  std::vector<std::string> dataDirs() {
    std::vector<std::string> dirs;
    if (auto home = dataHome(); !home.empty()) {
      dirs.push_back(std::move(home));
    }
    const char* configured = std::getenv("XDG_DATA_DIRS");
    const std::string_view search = configured && *configured ? configured : "/usr/local/share:/usr/share";
    for (const auto raw : StringUtils::split(search, ':')) {
      auto dir = StringUtils::unquote(StringUtils::trim(raw));
      if (!dir.empty() && !std::ranges::contains(dirs, dir)) {
        dirs.push_back(std::move(dir));
      }
    }
    return dirs;
  }
} // namespace xdg_paths
