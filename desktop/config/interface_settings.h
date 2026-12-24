#pragma once

#include "render/text/font_family.h"

#include <filesystem>
#include <gio/gio.h>
#include <string>
#include <vector>

class ConfigService;

namespace pollen::desktop::config {
  struct InterfacePreference {
    const char* key;
    const char* owner;
    const GVariantType* type = G_VARIANT_TYPE_STRING;
  };
  inline const InterfacePreference kInterfaceFont{"font-name", "interface_font"};
  inline const InterfacePreference kMonospaceFont{"monospace-font-name", "monospace_font"};
  inline constexpr char kBackup[] = "selection";

  std::string fontName(const std::string& family, int pixels);
  text::FontFamilies systemFonts(const ConfigService& config);
  // A new reference for an available key, or null when the interface schema is absent or incompatible.
  GSettings* interfaceSettings(const char* name, const GVariantType* type = G_VARIANT_TYPE_STRING);
  std::vector<std::filesystem::path> interfacePreferenceFiles();
  bool iconThemeInstalled(const std::string& name);
  std::string systemIconTheme();
  std::string systemGtkTheme();
} // namespace pollen::desktop::config
