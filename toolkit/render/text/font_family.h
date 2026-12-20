#pragma once

#include <string>
#include <string_view>

namespace text {

  // `configured` (trimmed) if non-empty, else fontconfig's "sans-serif". Toolkit settings such as GTK's are ignored.
  [[nodiscard]] std::string resolveFontFamily(std::string_view configured);

} // namespace text
