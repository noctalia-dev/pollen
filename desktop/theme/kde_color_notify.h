#pragma once

#include <string>

namespace pollen::desktop::theme {
  struct KdeChanges {
    bool colors = false;
    bool icons = false;
    bool fonts = false;
  };

  // Returns an error message if the session bus could not be notified.
  [[nodiscard]] std::string notifyKdeAppearanceChanged(KdeChanges changed);
} // namespace pollen::desktop::theme
