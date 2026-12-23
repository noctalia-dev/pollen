#pragma once

#include "shell/wayland/wayland_toplevels.h"
#include "umbriel/keyboard_layout_state.h"
#include "umbriel/workspace.h"
#include "wayland/wayland_connection.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct wl_output;
struct wl_surface;
struct ext_foreign_toplevel_handle_v1;
struct zwlr_layer_surface_v1;
class CompositorGlobals;
class ExtWorkspaceBackend;
class ForeignToplevels;
class LayerShell;
class ShellGlobals;
class UmbrielKeyboardBackend;
class UmbrielOutputBackend;
class UmbrielWorkspaceBackend;

namespace compositors {
  class CompositorEventSubscriptions;
  namespace umbriel {
    class UmbrielRuntime;
  }
} // namespace compositors

class CompositorPlatform {
public:
  using ChangeCallback = std::function<void()>;

  explicit CompositorPlatform(WaylandConnection& wayland);
  ~CompositorPlatform();

  CompositorPlatform(const CompositorPlatform&) = delete;
  CompositorPlatform& operator=(const CompositorPlatform&) = delete;

  void cleanup();

  WaylandConnection& wayland() noexcept { return m_wayland; }
  const WaylandConnection& wayland() const noexcept { return m_wayland; }
  wl_display* display() const noexcept;
  bool hasXdgActivation() const noexcept;
  std::string requestActivationToken(wl_surface* surface) const;
  std::string requestActivationToken(wl_surface* surface, std::uint32_t serial) const;
  bool hasGammaControl() const noexcept;
  const std::vector<WaylandOutput>& outputs() const noexcept;
  const WaylandOutput* findOutputByWl(wl_output* output) const;
  ForeignToplevels& foreignToplevels() const noexcept { return m_toplevels; }
  LayerShell& layerShell() const noexcept { return m_layerShell; }
  bool hasPointerPosition() const noexcept;
  wl_surface* lastPointerSurface() const noexcept;
  wl_surface* lastKeyboardSurface() const noexcept;
  double lastPointerX() const noexcept;
  double lastPointerY() const noexcept;
  std::uint32_t lastInputSerial() const noexcept;
  zwlr_layer_surface_v1* layerSurfaceFor(wl_surface* surface) const noexcept;
  void stopKeyRepeat();
  void setCursorShape(std::uint32_t serial, std::uint32_t shape);

  // The output with the focused workspace, else the one showing the keyboard-focused surface, else the first output.
  // nullptr only when no output is connected.
  wl_output* preferredInteractiveOutput() const;

  std::optional<ActiveToplevel> activeToplevel() const;
  wl_output* activeToplevelOutput() const;
  bool focusCompositorWindow(const std::string& windowId, bool warpPointer = false) const;
  // Primary click on one window; multi-window cycling continues to use focus.
  void focusOrMinimizeCompositorWindow(const std::string& windowId) const;
  void minimizeCompositorWindow(const std::string& windowId) const;
  void closeCompositorWindow(const std::string& windowId) const;

  void setToplevelChangeCallback(ChangeCallback callback);
  std::optional<std::string> focusedCompositorWindowId() const;
  // Live ext handle for an Umbriel window identifier, or nullptr if unavailable.
  ext_foreign_toplevel_handle_v1* extHandleForCompositorWindowId(std::string_view windowId) const;

  void setWorkspaceChangeCallback(const ChangeCallback& callback);
  void setOverviewChangeCallback(ChangeCallback callback);
  void activateWorkspace(wl_output* output, const std::string& id);
  void activateWorkspace(wl_output* output, const Workspace& workspace);
  std::vector<Workspace> workspaces() const;
  std::vector<Workspace> workspaces(wl_output* output) const;
  std::vector<WorkspaceWindowAssignment> workspaceWindowAssignments(wl_output* outputFilter = nullptr) const;
  // True when a scratchpad holds a visible window on this output.
  bool hasOnScreenOverlay(wl_output* outputFilter = nullptr) const;

  bool cycleKeyboardLayout() const;
  std::optional<KeyboardLayoutState> keyboardLayoutState() const;
  std::string currentKeyboardLayoutName() const;
  std::vector<std::string> keyboardLayoutNames() const;

  void setKeyboardLayoutChangeCallback(ChangeCallback callback);

  bool requestSessionExit() const;
  bool setOutputPower(bool on) const;

  bool isOverviewOpen() const noexcept;
  bool closeOverview() const;

  // Umbriel's IPC; also the poll source for its event stream.
  compositors::umbriel::UmbrielRuntime& umbrielRuntime() noexcept { return *m_runtime; }

  // Plugin event-stream subscriptions (platform.compositor.subscribe()); also the poll source for their sockets.
  compositors::CompositorEventSubscriptions& eventSubscriptions() noexcept { return *m_eventSubscriptions; }

private:
  // Coalesce IPC, WLR and ext notifications into one refresh per main-loop iteration.
  void notifyToplevelsChanged();
  void dispatchToplevelsChanged();
  std::string connectorNameForOutput(wl_output* output) const;

  WaylandConnection& m_wayland;
  ShellGlobals& m_shellGlobals;
  ForeignToplevels& m_toplevels;
  CompositorGlobals& m_compositorGlobals;
  LayerShell& m_layerShell;
  // Declared before the backends below: each unregisters its event handler from it on destruction.
  std::unique_ptr<compositors::umbriel::UmbrielRuntime> m_runtime;
  std::unique_ptr<compositors::CompositorEventSubscriptions> m_eventSubscriptions;
  std::unique_ptr<ExtWorkspaceBackend> m_extWorkspaces;
  std::unique_ptr<UmbrielWorkspaceBackend> m_workspaceState;
  std::unique_ptr<UmbrielKeyboardBackend> m_keyboard;
  std::unique_ptr<UmbrielOutputBackend> m_focusedOutput;
  ChangeCallback m_toplevelChangeCallback;
  bool m_toplevelNotifyPending = false;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
