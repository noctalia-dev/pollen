#pragma once

#include <string>

namespace pollen::desktop::theme {
  // Returns an error message if the session bus could not be notified.
  [[nodiscard]] std::string notifyKdeColorSchemeChanged();
} // namespace pollen::desktop::theme
