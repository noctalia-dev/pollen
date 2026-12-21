#include "shell/bar/widgets/dock/model.h"
#include "umbriel/compositor_platform.h"

namespace shell::dock {

  void DockModel::update(CompositorPlatform& platform, wl_output* output, const DockWidgetOptions& options) {
    std::vector<OutputSnapshot> snapshots;
    if (output && platform.findOutputByWl(output)) {
      for (const auto& monitor : platform.outputs()) {
        if (monitor.output && (options.showAllOutputs || monitor.output == output)) {
          snapshots.push_back(
              {monitor.output, platform.workspaces(monitor.output), platform.workspaceWindowAssignments(monitor.output)}
          );
        }
      }
    }
    project(std::move(snapshots), platform.focusedCompositorWindowId(), desktopEntries(), options);
  }

} // namespace shell::dock
