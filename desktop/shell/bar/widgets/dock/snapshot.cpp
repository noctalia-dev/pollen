#include "shell/bar/widgets/dock/model.h"
#include "umbriel/desktop_state.h"
#include "wayland/wayland_connection.h"

namespace shell::dock {

  void DockModel::update(
      umbriel::DesktopState& platform, WaylandConnection& wayland, wl_output* output, const DockWidgetOptions& options
  ) {
    std::vector<OutputSnapshot> snapshots;
    if (output && wayland.outputs().find(output)) {
      for (const auto& monitor : wayland.outputs()) {
        if (monitor.output && (options.showAllOutputs || monitor.output == output)) {
          snapshots.push_back({monitor.output, platform.workspaces(monitor.output), platform.windows(monitor.output)});
        }
      }
    }
    project(std::move(snapshots), platform.focusedWindowId(), desktopEntries(), options);
  }

} // namespace shell::dock
