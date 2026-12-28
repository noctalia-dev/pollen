#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace text {

  enum class FontRole { Interface, Monospace };

  struct FontFamilies {
    std::string regular = "sans-serif";
    std::string monospace = "monospace";
    bool operator==(const FontFamilies&) const = default;
  };

  // Empty families use the corresponding fontconfig alias.
  [[nodiscard]] std::string resolveFontFamily(std::string_view configured, FontRole role = FontRole::Interface);

  // The installed family the role's fontconfig alias selects at this pixel size.
  [[nodiscard]] std::string matchedFontFamily(FontRole role, int pixels);

  // Installed families sorted case-insensitively, listed again after registerFontFile(). Main thread only.
  [[nodiscard]] const std::vector<std::string>& installedFontFamilies(FontRole role = FontRole::Interface);

} // namespace text
