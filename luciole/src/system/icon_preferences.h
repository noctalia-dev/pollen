#pragma once

#include <filesystem>
#include <gio/gio.h>
#include <string>
#include <vector>

namespace luciole {
  // Caller owns the settings object; null when the schema or key is unavailable.
  GSettings* createInterfaceSettings(const char* key, const GVariantType* type = G_VARIANT_TYPE_STRING);
  std::vector<std::filesystem::path> gtkSettingsFiles();
  GSettings* createThemeSettings();
  std::string readIconTheme();
  std::vector<std::filesystem::path> iconPreferenceFiles();
} // namespace luciole
