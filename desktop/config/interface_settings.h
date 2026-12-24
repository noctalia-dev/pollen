#pragma once

#include <filesystem>
#include <gio/gio.h>
#include <string>
#include <vector>

namespace pollen::desktop::config {
  // A new reference for an available key, or null when the interface schema is absent or incompatible.
  GSettings* interfaceSettings(const char* name, const GVariantType* type = G_VARIANT_TYPE_STRING);
  std::vector<std::filesystem::path> iconPreferenceFiles();
  bool iconThemeInstalled(const std::string& name);
  std::string systemIconTheme();
} // namespace pollen::desktop::config
