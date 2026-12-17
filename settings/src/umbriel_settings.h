#pragma once

#include "registry.h"

namespace pollen {
  // Only the GUI override layer lives here. The registry supplies inherited values.
  [[nodiscard]] SettingsRegistry::SaveResult loadUmbrielSettings(SettingsRegistry& registry);
  [[nodiscard]] SettingsRegistry::SaveResult saveUmbrielSettings(SettingsRegistry& registry);
} // namespace pollen
