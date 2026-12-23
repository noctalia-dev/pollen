#pragma once

#include "shell/bar/widgets/workspaces/options.h"

struct Workspace;

namespace shell::workspaces {
  // `focused` marks an active workspace that gets the focused color.
  ColorSpec fillColor(const Workspace& workspace, bool focused, const WorkspacesWidgetOptions& options);
  ColorSpec textColor(const Workspace& workspace, bool focused, const WorkspacesWidgetOptions& options);
  ColorSpec readableColorForFill(const ColorSpec& fill);
} // namespace shell::workspaces
