#pragma once

#include <functional>

class PollSource;
class WaylandConnection;

namespace pollen::umbriel::ipc {
  class EventConnection;
}

namespace pollen::desktop::prompt {
  // Process Wayland, toolkit, GLib and optional prompt sources until the prompt exits or the display closes.
  void
  run(WaylandConnection& connection, const std::function<bool()>& keepRunning,
      umbriel::ipc::EventConnection* events = nullptr, PollSource* extra = nullptr);
} // namespace pollen::desktop::prompt
