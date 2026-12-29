#pragma once

#include "pollen-desktop-ipc/dock.h"

#include <string>
#include <vector>

struct DockWidgetOptions {
  std::vector<std::string> pinned;
  bool showRunning = true;
  bool combineByApp = true;
  bool showInstanceCount = true;
  bool showWindowTitle = false;
  bool liveWindowPreviews = true;
  pollen::desktop::ipc::dock::PreviewSize previewSize = pollen::desktop::ipc::dock::PreviewSize::Medium;
  bool showAllOutputs = false;
  bool onlyActiveWorkspace = false;
  std::vector<std::string> hiddenWorkspaces;
  bool groupByWorkspace = false;
  bool hideEmptyWorkspaces = true;
  pollen::desktop::ipc::dock::WorkspaceGroupContent workspaceGroupContent =
      pollen::desktop::ipc::dock::WorkspaceGroupContent::Icons;
  bool workspaceGroupCapsule = true;
  pollen::desktop::ipc::dock::WorkspaceLabel workspaceLabel = pollen::desktop::ipc::dock::WorkspaceLabel::Name;
  bool workspaceLabelBadge = false;
  pollen::desktop::ipc::dock::WorkspaceLabelPlacement workspaceLabelPlacement =
      pollen::desktop::ipc::dock::WorkspaceLabelPlacement::Inside;
  pollen::desktop::ipc::dock::Appearance appearance = pollen::desktop::ipc::dock::Appearance::Auto;
  float magnificationScale = 1.45F;
  bool iconShadow = true;
  bool preferSymbolicIcons = false;
  bool colorizeIcons = false;

  bool grouped() const noexcept { return groupByWorkspace && showRunning; }
};
