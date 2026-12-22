#pragma once

#include <cstdint>

namespace scripting {

  // A manifest's `plugin_api` is the oldest level the plugin needs. Raise the current level when plugins gain
  // something new, and the oldest one when plugins written for earlier levels stop working.
  inline constexpr std::uint32_t kOldestSupportedPluginApiVersion = 1;
  inline constexpr std::uint32_t kCurrentPluginApiVersion = 1;

  constexpr bool supportsPluginApiVersion(std::uint32_t version) {
    return version >= kOldestSupportedPluginApiVersion && version <= kCurrentPluginApiVersion;
  }

} // namespace scripting
