#pragma once

#include "ui/controls/flex.h"

#include <functional>
#include <memory>

class Label;
class WaylandConnection;
struct wl_output;

// Card bars shown over the region selection overlay.
namespace capture {

  // "Choose a display" with one button per output.
  [[nodiscard]] std::unique_ptr<Flex>
  buildFullscreenPickerBar(const WaylandConnection& wayland, const std::function<void(wl_output*)>& onPick);
  // Hidden bar whose label (stored in `hintOut`) explains how to confirm the region.
  [[nodiscard]] std::unique_ptr<Flex> buildConfirmHintBar(Label*& hintOut);

} // namespace capture
