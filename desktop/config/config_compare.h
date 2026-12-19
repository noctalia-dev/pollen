#pragma once

#include "config/config_types.h"

#include <string>
#include <vector>

namespace noctalia::config {

  bool isWidgetSettingOverridePath(const std::vector<std::string>& path);
  bool isPluginSettingOverridePath(const std::vector<std::string>& path);

  // Semantic equality across full Config snapshots (compares numeric widget/plugin settings
  // numerically and resolves bar monitor overrides before comparing).
  bool configEqual(const Config& a, const Config& b);

  ConfigChangeSet computeConfigChangeSet(const Config& prev, const Config& next);

} // namespace noctalia::config
