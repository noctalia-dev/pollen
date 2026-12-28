#pragma once

#include "community_palettes_json.h"
#include "community_plugins.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::community {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
      PluginStatus, id, name, author, icon, description, license, dependencies, source, git, official, local,
      compatible, deprecated, enabled, materialized, version, resolvedVersion, resolvedRevision, updateAvailable,
      availableVersion, heldBack, latestVersion, latestPluginApiVersion
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PluginCatalog, state, catalogId, plugins, failedSources, gitMissing)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PluginChange, id, catalogId, enabled)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PluginSource, name, kind, location, enabled)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SourceReview, state, reviewId, ids, conflicts, affected, error)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::community
