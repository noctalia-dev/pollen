#pragma once

#include "config/widget_settings_registry.h"

#include <vector>

namespace scripting {
  struct ManifestField;
  struct PluginManifest;
  class PluginTranslationCatalog;
} // namespace scripting

namespace settings {

  // Build settings specs from a plugin entry's declared setting schema.
  std::vector<WidgetSettingSpec> manifestSettingSpecs(
      const std::vector<scripting::ManifestField>& fields,
      const scripting::PluginTranslationCatalog* translations = nullptr
  );
  // Every key [plugin_settings."author/plugin"] accepts: the plugin's own settings, then each panel's.
  std::vector<WidgetSettingSpec> pluginSettingSpecs(
      const scripting::PluginManifest& manifest, const scripting::PluginTranslationCatalog* translations = nullptr
  );

} // namespace settings
