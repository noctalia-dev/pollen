#pragma once

#include "shell/bar/widgets/workspaces/options.h"
#include "umbriel/workspace.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct wl_output;

namespace shell::workspaces {
  struct State {
    Workspace workspace;
    wl_output* output = nullptr;
  };

  // What a pill looked like before a rebuild, so its successor can animate from there.
  struct Snapshot {
    std::string key;
    Workspace workspace;
    wl_output* output = nullptr;
    std::string label;
    bool showLabel = false;
    float width = 0.0F;
    float opacity = 1.0F;
  };

  struct Entry {
    Workspace workspace;
    wl_output* output = nullptr;
    std::string key;
    std::string label;
    bool showLabel = false;
    // The workspace is gone and its pill only shrinks away.
    bool exiting = false;
    const Snapshot* snapshot = nullptr;
  };

  // Ordered by how much of the row has to be redone.
  enum class Change : std::uint8_t {
    None,
    State,
    Visibility,
    Structure,
  };

  // Identifies a workspace across updates. Empty when it has no id, name or coordinates.
  std::string identityKey(const State& state);
  bool isHidden(const Workspace& workspace, const WorkspacesWidgetOptions& options);
  std::string label(const Workspace& workspace, std::size_t displayIndex, const WorkspacesWidgetOptions& options);
  bool showsLabel(
      const Workspace& workspace, std::string_view label, bool hasFocusedApp, const WorkspacesWidgetOptions& options
  );
  // The workspace name, unless the pill already shows it in full. Empty means no tooltip.
  std::string tooltip(const Workspace& workspace, std::string_view label, bool showLabel);

  Change compare(std::span<const State> before, std::span<const State> after, const WorkspacesWidgetOptions& options);

  // The current workspaces in order, with the snapshots that no longer have one kept in place as exiting entries.
  // The entries point into `snapshots`.
  std::vector<Entry> mergeEntries(
      std::span<const State> current, std::span<const Snapshot> snapshots, bool hasFocusedApp,
      const WorkspacesWidgetOptions& options
  );
} // namespace shell::workspaces
