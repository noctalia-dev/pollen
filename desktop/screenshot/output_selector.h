#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

class WaylandConnection;
struct wl_output;

namespace screenshot {

  // Outputs with a usable logical size.
  [[nodiscard]] std::vector<wl_output*> validOutputs(const WaylandConnection& wayland);
  // An output by connector name, description or index.
  [[nodiscard]] std::expected<wl_output*, std::string>
  resolveOutputSelector(const WaylandConnection& wayland, std::string_view selector);
} // namespace screenshot
