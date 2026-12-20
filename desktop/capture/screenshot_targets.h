#pragma once

#include "capture/screencopy_capture.h"

#include <expected>
#include <optional>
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

  // The output under a global logical point; nullptr between outputs.
  [[nodiscard]] wl_output* outputAtGlobalPoint(const WaylandConnection& wayland, double globalX, double globalY);
  // Bounding box of every output in global logical coordinates.
  [[nodiscard]] std::optional<LogicalRect> globalDesktopBounds(const WaylandConnection& wayland);

  // The window focused when an overlay opened (the overlay then takes focus), for its Window action.
  class RememberedWindow {
  public:
    void remember(CompositorPlatform& platform, WaylandConnection& wayland);
    // The remembered window if it still exists.
    [[nodiscard]] ext_foreign_toplevel_handle_v1* live(CompositorPlatform& platform) const;
    // Why live() has no window.
    [[nodiscard]] std::string unavailableReason() const;

  private:
    ext_foreign_toplevel_handle_v1* m_window = nullptr;
    std::string m_error;
  };

} // namespace capture
