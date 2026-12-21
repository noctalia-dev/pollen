#pragma once

#include "umbriel/compositor_platform.h"
#include "umbriel/workspace_backend.h"

#include <algorithm>
#include <vector>

// Smart auto-hide keeps the bar visible unless the active workspace has an unminimized window
// or the compositor presents a scratchpad over it.
namespace shell::smart_auto_hide {

  struct OutputContent {
    std::vector<Workspace> workspaces;
    std::vector<WorkspaceWindowAssignment> assignments;
    // The compositor presents an overlay holding at least one window on this output.
    bool overlayPresented = false;
  };

  [[nodiscard]] inline bool outputHasContent(const OutputContent& content) {
    const auto active =
        std::ranges::find_if(content.workspaces, [](const Workspace& workspace) { return workspace.active; });
    if (active == content.workspaces.end()) {
      // No reported active workspace (hotplug, transition): answer "empty", which keeps the surface
      // revealed instead of flapping.
      return false;
    }
    if (content.overlayPresented) {
      return true;
    }
    for (const auto& assignment : content.assignments) {
      if (assignment.minimizeState.has_value() && assignment.minimizeState->minimized) {
        continue;
      }
      if (!assignment.workspaceKey.empty() && assignment.workspaceKey == active->id) {
        return true;
      }
    }
    // The workspace snapshot may arrive before the windows snapshot.
    return content.assignments.empty() && active->occupied;
  }

  [[nodiscard]] inline OutputContent outputContent(const CompositorPlatform& platform, wl_output* output) {
    return OutputContent{
        .workspaces = platform.workspaces(output),
        .assignments = platform.workspaceWindowAssignments(output),
        .overlayPresented = platform.hasOnScreenOverlay(output),
    };
  }

  [[nodiscard]] inline bool smartWantsPinnedVisible(const CompositorPlatform& platform, wl_output* output) {
    const bool overviewOpen = platform.hasOverviewState() && platform.isOverviewOpen();
    return overviewOpen || !outputHasContent(outputContent(platform, output));
  }

} // namespace shell::smart_auto_hide
