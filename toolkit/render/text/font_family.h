#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace text {

  // `configured` (trimmed) if non-empty, else fontconfig's "sans-serif". Toolkit settings such as GTK's are ignored.
  [[nodiscard]] std::string resolveFontFamily(std::string_view configured);

  // Installed families sorted case-insensitively, listed once per process.
  [[nodiscard]] const std::vector<std::string>& installedFontFamilies();

} // namespace text
