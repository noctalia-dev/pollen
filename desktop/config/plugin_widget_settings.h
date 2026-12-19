#pragma once

#include "config/widget_settings_registry.h"

#include <vector>

namespace scripting {
  struct ManifestField;
  struct PluginEntry;
  class PluginTranslationCatalog;
} // namespace scripting

namespace settings {

  // Build settings specs from a plugin entry's declared setting schema.
  std::vector<WidgetSettingSpec> manifestSettingSpecs(
      const std::vector<scripting::ManifestField>& fields,
      const scripting::PluginTranslationCatalog* translations = nullptr
  );
  std::vector<WidgetSettingSpec> pluginPanelShellSettingSpecs(const scripting::PluginEntry& entry);

} // namespace settings
