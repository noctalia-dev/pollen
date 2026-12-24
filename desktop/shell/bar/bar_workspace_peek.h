#pragma once

#include "core/timer_manager.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
struct BarInstance;

// Briefly shows auto-hidden bars with show_on_workspace_switch when their output changes workspace.
class BarWorkspacePeek {
public:
  // All references must outlive this object.
  BarWorkspacePeek(
      const umbriel::DesktopState& platform, const WaylandConnection& wayland,
      const std::vector<std::unique_ptr<BarInstance>>& instances
  );

  void onWorkspaceChanged();
  // Records the workspace of a new output, so its first change is recognised as one.
  void onOutputChange();
  bool active() const noexcept;

private:
  void revealPending();

  const umbriel::DesktopState& m_platform;
  const WaylandConnection& m_wayland;
  const std::vector<std::unique_ptr<BarInstance>>& m_instances;
  Timer m_revealDebounce;
  Timer m_hideTimer;
  std::unordered_set<std::uint32_t> m_pendingOutputs;
  std::unordered_map<std::uint32_t, std::string> m_lastActiveByOutput;
};
