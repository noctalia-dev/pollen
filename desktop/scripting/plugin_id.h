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

  // Public plugin page on noctalia.dev for official/community catalog entries.
  inline std::optional<std::string> pluginWebsitePageUrl(std::string_view source, std::string_view id) {
    if (source != "official" && source != "community") {
      return std::nullopt;
    }
    const auto subdir = pluginSubdirFromId(id);
    if (!subdir.has_value()) {
      return std::nullopt;
    }
    return "https://noctalia.dev/plugins/" + std::string(source) + "/" + *subdir;
  }

} // namespace scripting
