#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

class CompositorPlatform;
class WaylandConnection;
struct ext_foreign_toplevel_handle_v1;
struct wl_output;

// What a screenshot request points at: outputs by selector, and the focused window.
namespace capture {

  // Outputs with a usable logical size.
  [[nodiscard]] std::vector<wl_output*> validOutputs(const WaylandConnection& wayland);
  // An output by connector name, description or index; the error is the complete IPC response.
  [[nodiscard]] std::expected<wl_output*, std::string>
  resolveOutputSelector(const WaylandConnection& wayland, std::string_view selector);
  // Focused window: compositor window id (Hyprland mapping or exact identity backend), else the
  // wlr activated toplevel matched by title and app id. Exact-identity backends fail explicitly
  // while the id join is pending instead of falling back to the title join.
  [[nodiscard]] std::expected<ext_foreign_toplevel_handle_v1*, std::string>
  resolveFocusedWindow(CompositorPlatform& platform, WaylandConnection& wayland);

} // namespace capture
