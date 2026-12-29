#pragma once

#include "wayland/surface.h"

#include <compare>
#include <map>
#include <string_view>
#include <unordered_set>

struct ToplevelIdentity {
  std::string_view appId;
  std::string_view title;
  bool activated;
  bool minimized;
  auto operator<=>(const ToplevelIdentity&) const = default;
};

// One bar layout pass. The string views borrow the Dock model until the targets are sent.
class MinimizeTargets {
public:
  bool empty() const { return m_groups.empty(); }

  void add(std::string_view id, ToplevelIdentity window, InputRect icon) {
    if (!m_windows.insert(id).second) {
      return;
    }
    auto& group = m_groups[window];
    if (group.windows == 0) {
      group.icon = icon;
    } else if (group.icon != icon) {
      group.icon = {};
    }
    ++group.windows;
  }

  void countHandle(ToplevelIdentity window) {
    if (const auto it = m_groups.find(window); it != m_groups.end()) {
      ++it->second.handles;
    }
  }

  // wlr-foreign-toplevel-management has no window ID. All indistinguishable
  // handles must share one visible icon on this output (dock_geometry_test).
  InputRect iconFor(ToplevelIdentity window) const {
    const auto it = m_groups.find(window);
    if (it == m_groups.end() || it->second.handles != it->second.windows) {
      return {};
    }
    return it->second.icon;
  }

private:
  struct Group {
    InputRect icon;
    std::size_t windows = 0;
    std::size_t handles = 0;
  };
  std::unordered_set<std::string_view> m_windows;
  std::map<ToplevelIdentity, Group> m_groups;
};
