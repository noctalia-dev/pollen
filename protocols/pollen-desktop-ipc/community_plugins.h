#pragma once

#include "community_palettes.h"

namespace pollen::desktop::ipc::community {
  inline constexpr auto kInvalidPluginChange = "invalid plugin change";
  inline constexpr auto kPluginCatalogChanged = "plugin catalog changed";
  inline constexpr auto kPluginBusy = "plugin busy";
  inline constexpr auto kPluginUnavailable = "plugin unavailable";
  inline constexpr auto kPluginSaveFailed = "failed to save plugin selection";

  struct PluginStatus {
    std::string id, name, author, icon, description, license;
    std::vector<std::string> dependencies;
    std::string source;
    bool git = false, official = false, local = false;
    bool compatible = false, deprecated = false, enabled = false, materialized = false;
    // The installed version if present, otherwise the version this desktop can install.
    std::string version;
    std::string resolvedVersion, resolvedRevision;
    bool updateAvailable = false;
    std::string availableVersion;
    // An older compatible release was selected instead of the source's latest release.
    bool heldBack = false;
    std::string latestVersion;
    std::uint32_t latestPluginApiVersion = 0;
  };

  struct PluginCatalog {
    State state = State::Failed;
    std::string catalogId;
    std::vector<PluginStatus> plugins;
    std::vector<std::string> failedSources;
    bool gitMissing = false;
  };

  struct PluginChange {
    std::string id, catalogId;
    bool enabled = false;
  };
} // namespace pollen::desktop::ipc::community
