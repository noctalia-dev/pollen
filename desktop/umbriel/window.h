#pragma once

#include "system/window_state.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

struct ToplevelIconPixels;

namespace umbriel {
  struct Window {
    std::string windowId;
    std::string workspaceId;
    std::string appId;
    std::string title;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::string iconName;
    std::shared_ptr<const ToplevelIconPixels> iconPixels;
    std::optional<WindowMinimizeState> minimizeState;

    bool operator==(const Window&) const = default;
  };
} // namespace umbriel
