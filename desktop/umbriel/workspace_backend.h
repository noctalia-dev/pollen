#pragma once

#include "system/window_state.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <vector>

struct wl_output;
struct ext_workspace_manager_v1;

struct Workspace {
  std::string id;
  std::string name;
  std::vector<std::uint32_t> coordinates;
  std::optional<std::uint32_t> index;
  bool active = false;
  bool urgent = false;
  bool occupied = false;
};

struct WorkspaceWindow {
  std::string windowId;
  std::string workspaceId;
  std::string workspaceKey;
  std::string appId;
  std::string title;
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::string outputName;
  std::optional<WindowMinimizeState> minimizeState;
};

struct ToplevelIconPixels;

struct WorkspaceWindowAssignment {
  std::string windowId;
  // Exact Workspace::id, never the display name or index.
  std::string workspaceKey;
  std::string appId;
  std::string title;
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::string iconName;
  std::shared_ptr<const ToplevelIconPixels> iconPixels;
  std::optional<WindowMinimizeState> minimizeState;
};

class WorkspaceBackend {
public:
  using ChangeCallback = std::function<void()>;

  virtual ~WorkspaceBackend() = default;

  virtual const char* backendName() const = 0;
  virtual bool isAvailable() const noexcept = 0;
  virtual void setChangeCallback(ChangeCallback callback) = 0;
  virtual void activateForOutput(wl_output* output, const std::string& id) = 0;
  virtual std::vector<Workspace> all() const = 0;
  virtual std::vector<Workspace> forOutput(wl_output* output) const = 0;
  virtual void cleanup() = 0;
};

class ExtWorkspaceProtocolBinder {
public:
  virtual ~ExtWorkspaceProtocolBinder() = default;
  virtual void bindExtWorkspace(ext_workspace_manager_v1* manager) = 0;
};

namespace compositors {

  class WorkspaceMetadataBackend {
  public:
    using ChangeCallback = std::function<void()>;

    virtual ~WorkspaceMetadataBackend() = default;
    virtual void setChangeCallback(ChangeCallback callback) = 0;
    // Overrides take ownership of the callback.
    // NOLINTNEXTLINE(performance-unnecessary-value-param)
    virtual void setWindowChangeCallback(ChangeCallback callback) { (void)callback; }
    // Overrides take ownership of the callback.
    // NOLINTNEXTLINE(performance-unnecessary-value-param)
    virtual void setOverviewChangeCallback(ChangeCallback callback) { (void)callback; }
    virtual int pollFd() const noexcept { return -1; }
    virtual short pollEvents() const noexcept { return POLLIN | POLLHUP | POLLERR; }
    virtual int pollTimeoutMs() const noexcept { return -1; }
    virtual void dispatchPoll(short /*revents*/) {}
    virtual void apply(std::vector<Workspace>& /*workspaces*/, const std::string& /*outputName*/ = {}) const {}
    // A visible scratchpad holds windows outside the workspace list.
    virtual bool hasOnScreenOverlay(const std::string& /*outputName*/ = {}) const { return false; }
    virtual std::vector<WorkspaceWindow> workspaceWindows(const std::string& /*outputName*/ = {}) const { return {}; }
    virtual std::optional<std::string> focusedWindowId() const { return std::nullopt; }
    virtual bool focusWindowById(const std::string& /*windowId*/, bool /*warpPointer*/ = false) { return false; }
    virtual bool closeWindowById(const std::string& /*windowId*/) { return false; }
    virtual std::optional<WindowMinimizeState> windowMinimizeState(std::string_view /*windowId*/) const {
      return std::nullopt;
    }
    virtual bool minimizeWindowById(const std::string& /*windowId*/) { return false; }
    virtual bool canTrackOverviewState() const noexcept { return false; }
    virtual bool hasOverviewState() const noexcept { return false; }
    virtual bool isOverviewOpen() const noexcept { return true; }
    virtual void cleanup() = 0;
  };

} // namespace compositors
