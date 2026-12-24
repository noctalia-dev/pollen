#pragma once

#include "icons/desktop_entry.h"
#include "shell/bar/widgets/dock/options.h"
#include "umbriel/window.h"
#include "umbriel/workspace.h"

#include <span>
#include <unordered_map>
#include <vector>

namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
struct wl_output;

namespace shell::dock {
  std::vector<std::string> normalizedPins(std::span<const std::string> pinned);
  bool includesWorkspace(const Workspace& workspace, const DockWidgetOptions& options);

  struct Tile {
    std::string key;
    std::string appId;
    std::optional<DesktopEntry> entry;
    std::vector<std::size_t> members;
    bool favorite = false;
    bool active = false;
    bool allMinimized = false;
    std::size_t selected = 0;
  };

  struct Group {
    Workspace workspace;
    wl_output* output = nullptr;
    std::string label;
    std::size_t first = 0;
    std::size_t end = 0;
    std::size_t count = 0;
    bool visible = true;
  };

  struct OutputSnapshot {
    wl_output* output;
    std::vector<Workspace> workspaces;
    std::vector<umbriel::Window> windows;
  };

  struct DockModel {
    std::vector<umbriel::Window> windows;
    std::vector<wl_output*> windowOutputs;
    std::vector<Tile> tiles;
    std::vector<Group> groups;
    std::size_t favorites = 0;
    std::optional<std::string> focused;
    std::uint64_t generation = 0;
    // Menu text and actions can change without invalidating the current gesture.
    std::uint64_t revision = 0;

    void update(
        umbriel::DesktopState& platform, WaylandConnection& wayland, wl_output* output, const DockWidgetOptions& options
    );
    void project(
        std::vector<OutputSnapshot> outputs, std::optional<std::string> focus, std::span<const DesktopEntry> entries,
        const DockWidgetOptions& options
    );
    const std::string& title(const Tile& tile) const;
    const umbriel::Window* target(const Tile& tile, bool cycle) const;
    std::optional<std::size_t> adjacent(int direction, const DockWidgetOptions& options, wl_output* host) const;

  private:
    std::unordered_map<std::string, std::uint64_t> m_focusOrder;
    std::uint64_t m_focusSerial = 0;
  };
} // namespace shell::dock
