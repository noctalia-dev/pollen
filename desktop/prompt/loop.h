#pragma once

#include <functional>

class WaylandConnection;

namespace pollen::desktop::prompt {
  // Process Wayland, toolkit and GLib events together until update requests an exit or the display closes.
  void run(WaylandConnection& connection, const std::function<bool()>& keepRunning);
} // namespace pollen::desktop::prompt
