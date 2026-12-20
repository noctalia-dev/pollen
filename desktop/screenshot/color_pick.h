#pragma once

#include <cstdint>

class ClipboardService;
class NotificationManager;

namespace screenshot {

  // Copies a picked color to the clipboard and reports it with a swatch.
  void deliverPickedColor(std::uint32_t rgb, NotificationManager& notifications, ClipboardService* clipboard);

} // namespace screenshot
