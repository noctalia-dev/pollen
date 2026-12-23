#pragma once

#include <cctype>
#include <string_view>

namespace pollen::desktop::ipc {
  inline bool isValidPluginIdSegment(std::string_view segment) {
    if (segment.empty()) {
      return false;
    }
    const auto first = static_cast<unsigned char>(segment.front());
    if (std::isalnum(first) == 0) {
      return false;
    }
    for (const char ch : segment) {
      const auto c = static_cast<unsigned char>(ch);
      if (std::isalnum(c) != 0 || ch == '_' || ch == '-' || ch == '.') {
        continue;
      }
      return false;
    }
    return segment != "." && segment != "..";
  }

  inline bool isValidPluginId(std::string_view id) {
    const std::size_t slash = id.find('/');
    if (slash == std::string_view::npos || id.find('/', slash + 1) != std::string_view::npos) {
      return false;
    }
    return isValidPluginIdSegment(id.substr(0, slash)) && isValidPluginIdSegment(id.substr(slash + 1));
  }

  // Canonical entry id: "author/plugin:entry", exactly one ':', with the entry segment
  // held to the same flat-identifier rules as the plugin segments.
  inline bool isValidPluginEntryId(std::string_view id) {
    const std::size_t colon = id.find(':');
    if (colon == std::string_view::npos || id.find(':', colon + 1) != std::string_view::npos) {
      return false;
    }
    return isValidPluginId(id.substr(0, colon)) && isValidPluginIdSegment(id.substr(colon + 1));
  }

} // namespace pollen::desktop::ipc
