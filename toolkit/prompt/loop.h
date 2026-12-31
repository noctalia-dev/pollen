#pragma once

#include <functional>

class PollSource;
class WaylandConnection;

namespace pollen::prompt {
  // Process Wayland, toolkit, GLib and optional prompt sources until the prompt exits or the display closes.
  void run(WaylandConnection& connection, const std::function<bool()>& keepRunning, PollSource* extra = nullptr);
} // namespace pollen::prompt
