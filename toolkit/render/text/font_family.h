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

  // A desktop font setting such as "Inter Bold 11", reduced to what text can follow.
  struct NamedFont {
    std::string family; // empty when the name has none
    float pixels = 0;   // logical px; 0 when the name has no size
  };
  [[nodiscard]] NamedFont parseFontName(const std::string& name);
  // The font setting for a family at a logical pixel size.
  [[nodiscard]] std::string fontName(const std::string& family, int pixels);

  // Logical pixels are independent of output scale.
  constexpr double pointsFromPixels(double pixels) { return pixels * 72.0 / 96.0; }
  constexpr double pixelsFromPoints(double points) { return points * 96.0 / 72.0; }

  // Empty families use the corresponding fontconfig alias.
  [[nodiscard]] std::string resolveFontFamily(std::string_view configured, FontRole role = FontRole::Interface);

  // The installed family the role's fontconfig alias selects at this pixel size.
  [[nodiscard]] std::string matchedFontFamily(FontRole role, int pixels);

  // Installed families sorted case-insensitively, listed again after registerFontFile(). Main thread only.
  [[nodiscard]] const std::vector<std::string>& installedFontFamilies(FontRole role = FontRole::Interface);

} // namespace text
