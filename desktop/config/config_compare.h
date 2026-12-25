#pragma once

#include "config/config_types.h"

#include <optional>
#include <string>
#include <vector>

namespace pollen::desktop::config {

  // Flat settings key of a widget override, including nested font paths.
  std::optional<std::string> widgetSettingOverrideKey(const std::vector<std::string>& path);
  bool isPluginSettingOverridePath(const std::vector<std::string>& path);

  // Compares numbers by value, so 12 equals 12.0.
  bool widgetSettingEqual(const WidgetSettingValue& a, const WidgetSettingValue& b);
  // Semantic equality across full Config snapshots (compares numeric widget/plugin settings
  // numerically and resolves bar monitor overrides before comparing).
  bool configEqual(const Config& a, const Config& b);
  // The editor does not own the global enable switch.
  bool desktopWidgetLayoutsEqual(const DesktopWidgetsConfig& a, const DesktopWidgetsConfig& b);

  ConfigChangeSet computeConfigChangeSet(const Config& prev, const Config& next);

} // namespace pollen::desktop::config
