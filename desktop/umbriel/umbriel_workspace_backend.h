#pragma once

#include "umbriel/umbriel_event_handler.h"
#include "umbriel/workspace.h"

#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace compositors::umbriel {
  class UmbrielRuntime;
} // namespace compositors::umbriel

// Umbriel's IPC occupancy, window and overview snapshots. Workspace order and names come from the ext-workspace
// list; both use the same stable workspace IDs, independent of output.
class UmbrielWorkspaceBackend final : public compositors::umbriel::UmbrielEventHandler {
public:
  using ChangeCallback = std::function<void()>;

  explicit UmbrielWorkspaceBackend(compositors::umbriel::UmbrielRuntime& runtime);

  void setChangeCallback(ChangeCallback callback);
  void setWindowChangeCallback(ChangeCallback callback);
  void setOverviewChangeCallback(ChangeCallback callback);
  // False until the first snapshot arrives.
  bool isOverviewOpen() const noexcept { return m_overviewOpen; }
  void handleEvent(std::string_view event, const nlohmann::json& data) override;
  void handleStreamReset() override;
  void applyOccupancy(std::vector<Workspace>& workspaces) const;
  // A visible scratchpad holds windows outside the workspace list. An empty output name matches every output.
  bool hasOnScreenOverlay(const std::string& outputName) const;
  // Icons are left empty. An empty output name matches every output.
  std::vector<WorkspaceWindowAssignment> workspaceWindows(const std::string& outputName) const;
  const std::optional<std::string>& focusedWindowId() const noexcept { return m_focusedWindowId; }
  bool focusWindowById(const std::string& windowId, bool warpPointer);
  bool closeWindowById(const std::string& windowId);
  std::optional<WindowMinimizeState> windowMinimizeState(std::string_view windowId) const;
  bool minimizeWindowById(const std::string& windowId);

private:
  struct Window {
    std::string workspaceId;
    std::string appId;
    std::string title;
    // Empty unless the window belongs to a scratchpad; members carry no workspace id.
    std::string scratchpad;
    std::string output;
    // On screen: pinned, on the active workspace, or presented by a visible scratchpad.
    bool visible = false;
    bool active = false;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::optional<WindowMinimizeState> minimizeState;

    bool operator==(const Window&) const = default;
  };

  std::unordered_set<std::string> m_occupiedWorkspaceIds;
  // IPC window snapshot in wire order: (window id, window).
  std::vector<std::pair<std::string, Window>> m_windows;
  std::optional<std::string> m_focusedWindowId;
  bool m_overviewKnown = false;
  bool m_overviewOpen = false;
  ChangeCallback m_changeCallback;
  ChangeCallback m_windowChangeCallback;
  ChangeCallback m_overviewChangeCallback;

  void notifyChanged() const;
  void notifyWindowsChanged() const;
  void notifyOverviewChanged() const;
};
