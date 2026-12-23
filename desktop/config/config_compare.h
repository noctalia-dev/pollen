#pragma once

#include "config/config_types.h"

#include <optional>
#include <string>
#include <vector>

namespace pollen::desktop::config {

  // Flat settings key of a {"widget", name, key} path, or of {"widget", name, "font", key}.
  std::optional<std::string> widgetSettingOverrideKey(const std::vector<std::string>& path);
  bool isPluginSettingOverridePath(const std::vector<std::string>& path);

  // Semantic equality across full Config snapshots (compares numeric widget/plugin settings
  // numerically and resolves bar monitor overrides before comparing).
  bool configEqual(const Config& a, const Config& b);

  ConfigChangeSet computeConfigChangeSet(const Config& prev, const Config& next);

} // namespace pollen::desktop::config
