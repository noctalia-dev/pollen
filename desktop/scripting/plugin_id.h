#pragma once

#include "pollen-desktop-ipc/plugin_id.h"

#include <optional>
#include <string>
#include <string_view>

namespace scripting {

  using pollen::desktop::ipc::isValidPluginId;
  using pollen::desktop::ipc::isValidPluginIdSegment;

  // Canonical entry id: "author/plugin:entry", exactly one ':', with the entry segment
  // held to the same flat-identifier rules as the plugin segments.
  inline bool isValidPluginEntryId(std::string_view id) {
    const std::size_t colon = id.find(':');
    if (colon == std::string_view::npos || id.find(':', colon + 1) != std::string_view::npos) {
      return false;
    }
    return isValidPluginId(id.substr(0, colon)) && isValidPluginIdSegment(id.substr(colon + 1));
  }

  // Repo subdir for a plugin id by convention: "author/foo" lives at "foo/".
  inline std::optional<std::string> pluginSubdirFromId(std::string_view id) {
    if (!isValidPluginId(id)) {
      return std::nullopt;
    }
    return std::string(id.substr(id.find('/') + 1));
  }

} // namespace scripting
