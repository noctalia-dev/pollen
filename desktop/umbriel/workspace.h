#pragma once

#include "system/window_state.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct ToplevelIconPixels;

struct Workspace {
  std::string id;
  std::string name;
  std::vector<std::uint32_t> coordinates;
  bool active = false;
  bool urgent = false;
  bool occupied = false;
};

struct WorkspaceWindowAssignment {
  std::string windowId;
  // Exact Workspace::id, never the display name.
  std::string workspaceKey;
  std::string appId;
  std::string title;
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::string iconName;
  std::shared_ptr<const ToplevelIconPixels> iconPixels;
  std::optional<WindowMinimizeState> minimizeState;
};
