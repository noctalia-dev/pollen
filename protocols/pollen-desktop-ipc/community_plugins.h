#pragma once

#include "community_palettes.h"

namespace pollen::desktop::ipc::community {
  inline constexpr auto kInvalidPluginChange = "invalid plugin change";
  inline constexpr auto kPluginCatalogChanged = "plugin catalog changed";
  inline constexpr auto kPluginBusy = "plugin busy";
  inline constexpr auto kPluginUnavailable = "plugin unavailable";
  inline constexpr auto kPluginSaveFailed = "failed to save plugin selection";
  inline constexpr auto kPluginRemoveFailed = "failed to delete plugin files";
  inline constexpr auto kOfficialSourceName = "official";
  inline constexpr auto kSourceGit = "git";
  inline constexpr auto kSourcePath = "path";
  inline constexpr auto kSourceAdd = "add";
  inline constexpr auto kSourceRemove = "remove";
  inline constexpr auto kSourceAction = "action";
  inline constexpr auto kSourceRecord = "source";
  inline constexpr auto kSourceReviewId = "reviewId";
  inline constexpr auto kInvalidSource = "invalid source";
  inline constexpr auto kDuplicateSource = "duplicate source";
  inline constexpr auto kSourceOffline = "source offline";
  inline constexpr auto kSourceUnavailable = "source unavailable";
  inline constexpr auto kSourceChanged = "source changed";
  inline constexpr auto kSourceSaveFailed = "source save failed";
  inline constexpr auto kSourceCleanupFailed = "source cleanup failed";

  struct PluginSource {
    std::string name, kind, location;
    bool enabled = true;
    bool operator==(const PluginSource&) const = default;
  };

  struct SourceReview {
    State state = State::Loading;
    std::string reviewId;
    std::vector<std::string> ids, conflicts, affected;
    std::string error;
  };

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

  enum class PluginAction : std::uint8_t { Invalid, Enable, Disable, Update, Uninstall };

  struct PluginChange {
    std::string id, catalogId;
    PluginAction action = PluginAction::Invalid;
  };
} // namespace pollen::desktop::ipc::community
