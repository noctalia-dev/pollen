#pragma once

#include "umbriel/keyboard_layout_state.h"
#include "umbriel/window.h"
#include "umbriel/workspace.h"
#include "wayland/wayland_connection.h"

#include <functional>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

class ForeignToplevels;

namespace umbriel {
  enum class WorkspaceMove { Window, Column };
  enum class LayoutAction {
    MoreMasters,
    FewerMasters,
    CenterColumn,
    ToggleFloating,
    TogglePinned,
    ToggleFullscreen,
    ToggleMaximize,
    CenterWindow
  };

  class DesktopState {
  public:
    using ChangeCallback = std::function<void()>;

    explicit DesktopState(WaylandConnection& wayland);
    ~DesktopState();
    DesktopState(const DesktopState&) = delete;
    DesktopState& operator=(const DesktopState&) = delete;

    void handleEvent(std::string_view event, const nlohmann::json& data);
    void reset();

    void setWorkspaceChangeCallback(ChangeCallback callback) { m_workspaceChangeCallback = std::move(callback); }
    void setToplevelChangeCallback(ChangeCallback callback);
    void setOverviewChangeCallback(ChangeCallback callback) { m_overviewChangeCallback = std::move(callback); }
    void setKeyboardLayoutChangeCallback(ChangeCallback callback) { m_keyboardChangeCallback = std::move(callback); }
    void setSubmapChangeCallback(std::function<void(bool)> callback) { m_submapChangeCallback = std::move(callback); }

    const WaylandOutput* preferredInteractiveOutputInfo() const;
    wl_output* preferredInteractiveOutput() const;
    const std::vector<Workspace>& workspaces(wl_output* output) const;
    const Workspace* focusedWorkspace() const;
    const Window* workspaceWindow() const;
    std::string_view submap() const { return m_submap ? std::string_view(*m_submap) : std::string_view{}; }
    bool setWorkspaceLayout(Layout layout) const;
    bool cycleWorkspaceLayout(bool forward) const;
    bool runLayoutAction(LayoutAction command) const;
    bool setPrimaryExtent(double fraction) const;
    bool moveToWorkspace(wl_output* output, const Workspace& workspace, WorkspaceMove target) const;
    bool activateWorkspace(wl_output* output, const Workspace& workspace) const;
    bool hasVisibleScratchpad(wl_output* output = nullptr) const;
    bool hasVisibleFullscreen(wl_output* output) const;
    const std::optional<std::string>& focusedWindowId() const noexcept { return m_focusedWindowId; }
    std::vector<Window> windows(wl_output* output = nullptr) const;
    bool focusWindow(const std::string& windowId, bool warpPointer = false) const;
    void focusOrMinimizeWindow(const std::string& windowId) const;
    void minimizeWindow(const std::string& windowId) const;
    void closeWindow(const std::string& windowId) const;

    const std::optional<KeyboardLayoutState>& keyboardLayout() const noexcept { return m_keyboardLayout; }
    bool cycleKeyboardLayout() const;
    bool isOverviewOpen() const noexcept { return m_overviewOpen.value_or(false); }
    bool closeOverview() const;
    bool requestSessionExit() const;
    bool setOutputPower(bool on) const;

  private:
    struct WindowEntry {
      Window window;
      std::string output;
      std::string scratchpad;
      bool visible = false;
      bool operator==(const WindowEntry&) const = default;
    };

    void updateWorkspaces(const nlohmann::json& data);
    void updateWindows(const nlohmann::json& data);
    void notifyToplevelsChanged();
    bool canMinimize(const std::string& windowId) const;

    WaylandConnection& m_wayland;
    ForeignToplevels& m_toplevels;
    std::unordered_map<std::string, std::vector<Workspace>> m_workspaces;
    std::string m_focusedOutput;
    std::vector<WindowEntry> m_windows;
    std::optional<std::string> m_focusedWindowId;
    std::optional<KeyboardLayoutState> m_keyboardLayout;
    std::optional<std::string> m_submap;
    std::optional<bool> m_overviewOpen;
    ChangeCallback m_workspaceChangeCallback;
    ChangeCallback m_toplevelChangeCallback;
    ChangeCallback m_overviewChangeCallback;
    ChangeCallback m_keyboardChangeCallback;
    std::function<void(bool)> m_submapChangeCallback;
    bool m_toplevelNotifyPending = false;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>();
  };
} // namespace umbriel
