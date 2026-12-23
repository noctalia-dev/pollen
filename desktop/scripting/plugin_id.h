#pragma once

#include "pollen-desktop-ipc/plugin_id.h"

#include <optional>
#include <string>
#include <string_view>

namespace scripting {

  using pollen::desktop::ipc::isValidPluginEntryId;
  using pollen::desktop::ipc::isValidPluginId;
  using pollen::desktop::ipc::isValidPluginIdSegment;

  // Repo subdir for a plugin id by convention: "author/foo" lives at "foo/".
  inline std::optional<std::string> pluginSubdirFromId(std::string_view id) {
    if (!isValidPluginId(id)) {
      return std::nullopt;
    }
    return std::string(id.substr(id.find('/') + 1));
  }

} // namespace scripting
