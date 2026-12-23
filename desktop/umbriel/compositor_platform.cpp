#include "umbriel/compositor_platform.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "shell/wayland/compositor_globals.h"
#include "shell/wayland/foreign_toplevels.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/shell_globals.h"
#include "umbriel/compositor_event_subscriptions.h"
#include "umbriel/ext_workspace_backend.h"
#include "umbriel/umbriel_keyboard_backend.h"
#include "umbriel/umbriel_output_backend.h"
#include "umbriel/umbriel_runtime.h"
#include "umbriel/umbriel_workspace_backend.h"

#include <tuple>
#include <utility>

namespace {

  constexpr Logger kLog("compositor_platform");

} // namespace

CompositorPlatform::CompositorPlatform(WaylandConnection& wayland)
    : m_wayland(wayland), m_shellGlobals(wayland.extension<ShellGlobals>()),
      m_toplevels(wayland.extension<ForeignToplevels>()), m_compositorGlobals(wayland.extension<CompositorGlobals>()),
      m_layerShell(wayland.extension<LayerShell>()),
      m_runtime(std::make_unique<compositors::umbriel::UmbrielRuntime>()),
      m_eventSubscriptions(std::make_unique<compositors::CompositorEventSubscriptions>()),
      m_extWorkspaces(std::make_unique<ExtWorkspaceBackend>()),
      m_workspaceState(std::make_unique<UmbrielWorkspaceBackend>(*m_runtime)),
      m_keyboard(std::make_unique<UmbrielKeyboardBackend>(*m_runtime)),
      m_focusedOutput(std::make_unique<UmbrielOutputBackend>(*m_runtime)) {
  m_compositorGlobals.setWorkspaceManagerCallback([this](ext_workspace_manager_v1* manager) {
    m_extWorkspaces->bindExtWorkspace(manager);
  });
}

CompositorPlatform::~CompositorPlatform() {
  m_compositorGlobals.setWorkspaceManagerCallback({});
  m_toplevels.setChangeCallback({});
  m_workspaceState->setChangeCallback({});
  m_workspaceState->setWindowChangeCallback({});
  m_workspaceState->setOverviewChangeCallback({});
  m_extWorkspaces->setChangeCallback({});
  cleanup();
}

void CompositorPlatform::cleanup() {
  m_runtime->cleanup();
  m_extWorkspaces->cleanup();
}

wl_display* CompositorPlatform::display() const noexcept { return m_wayland.display(); }
bool CompositorPlatform::hasXdgActivation() const noexcept { return m_wayland.hasXdgActivation(); }
std::string CompositorPlatform::requestActivationToken(wl_surface* surface) const {
  return m_wayland.requestActivationToken(surface);
}
std::string CompositorPlatform::requestActivationToken(wl_surface* surface, std::uint32_t /*serial*/) const {
  return m_wayland.requestActivationToken(surface);
}
bool CompositorPlatform::hasGammaControl() const noexcept { return m_shellGlobals.gammaControlManager() != nullptr; }
const std::vector<WaylandOutput>& CompositorPlatform::outputs() const noexcept { return m_wayland.outputs(); }
const WaylandOutput* CompositorPlatform::findOutputByWl(wl_output* output) const {
  return m_wayland.findOutputByWl(output);
}
bool CompositorPlatform::hasPointerPosition() const noexcept { return m_wayland.hasPointerPosition(); }
wl_surface* CompositorPlatform::lastPointerSurface() const noexcept { return m_wayland.lastPointerSurface(); }
wl_surface* CompositorPlatform::lastKeyboardSurface() const noexcept { return m_wayland.lastKeyboardSurface(); }
double CompositorPlatform::lastPointerX() const noexcept { return m_wayland.lastPointerX(); }
double CompositorPlatform::lastPointerY() const noexcept { return m_wayland.lastPointerY(); }
std::uint32_t CompositorPlatform::lastInputSerial() const noexcept { return m_wayland.lastInputSerial(); }
zwlr_layer_surface_v1* CompositorPlatform::layerSurfaceFor(wl_surface* surface) const noexcept {
  return m_layerShell.layerSurfaceFor(surface);
}
void CompositorPlatform::stopKeyRepeat() { m_wayland.stopKeyRepeat(); }
void CompositorPlatform::setCursorShape(std::uint32_t serial, std::uint32_t shape) {
  m_wayland.setCursorShape(serial, shape);
}

wl_output* CompositorPlatform::preferredInteractiveOutput() const {
  const auto& outputs = m_wayland.outputs();
  if (const auto name = m_focusedOutput->focusedOutputName()) {
    for (const auto& output : outputs) {
      if (output.connectorName == *name && output.output != nullptr) {
        return output.output;
      }
    }
  }
  if (auto* surface = m_wayland.lastKeyboardSurface()) {
    if (auto* output = m_wayland.outputForSurface(surface)) {
      return output;
    }
  }
  return outputs.empty() ? nullptr : outputs.front().output;
}

std::optional<ActiveToplevel> CompositorPlatform::activeToplevel() const { return m_toplevels.activeToplevel(); }
wl_output* CompositorPlatform::activeToplevelOutput() const { return m_toplevels.activeToplevelOutput(); }

bool CompositorPlatform::focusCompositorWindow(const std::string& windowId, bool warpPointer) const {
  if (windowId.empty() || !m_workspaceState->focusWindowById(windowId, warpPointer)) {
    kLog.warn("could not focus window '{}'", windowId);
    return false;
  }
  return true;
}

void CompositorPlatform::focusOrMinimizeCompositorWindow(const std::string& windowId) const {
  if (focusedCompositorWindowId() == windowId) {
    const auto state = m_workspaceState->windowMinimizeState(windowId);
    if (state && state->minimizable && !state->minimized) {
      minimizeCompositorWindow(windowId);
      return;
    }
  }
  focusCompositorWindow(windowId);
}

void CompositorPlatform::minimizeCompositorWindow(const std::string& windowId) const {
  if (!m_workspaceState->minimizeWindowById(windowId)) {
    kLog.warn("could not minimize window '{}'", windowId);
  }
}

void CompositorPlatform::closeCompositorWindow(const std::string& windowId) const {
  if (!m_workspaceState->closeWindowById(windowId)) {
    kLog.warn("could not close window '{}'", windowId);
  }
}

void CompositorPlatform::setToplevelChangeCallback(ChangeCallback callback) {
  m_toplevelChangeCallback = std::move(callback);
  const auto changed = [this] { notifyToplevelsChanged(); };
  m_toplevels.setChangeCallback(changed);
  m_workspaceState->setWindowChangeCallback(changed);
}

std::optional<std::string> CompositorPlatform::focusedCompositorWindowId() const {
  return m_workspaceState->focusedWindowId();
}
ext_foreign_toplevel_handle_v1* CompositorPlatform::extHandleForCompositorWindowId(std::string_view windowId) const {
  return m_toplevels.extHandleForIdentifier(windowId);
}

void CompositorPlatform::setWorkspaceChangeCallback(const ChangeCallback& callback) {
  m_extWorkspaces->setChangeCallback(callback);
  m_workspaceState->setChangeCallback(callback);
}
void CompositorPlatform::setOverviewChangeCallback(ChangeCallback callback) {
  m_workspaceState->setOverviewChangeCallback(std::move(callback));
}
void CompositorPlatform::activateWorkspace(wl_output* output, const std::string& id) {
  if (m_wayland.findOutputByWl(output) != nullptr) {
    m_extWorkspaces->activateForOutput(output, id);
  }
}
void CompositorPlatform::activateWorkspace(wl_output* output, const Workspace& workspace) {
  activateWorkspace(output, workspace.id);
}
std::vector<Workspace> CompositorPlatform::workspaces() const {
  auto list = m_extWorkspaces->all();
  m_workspaceState->applyOccupancy(list);
  return list;
}
std::vector<Workspace> CompositorPlatform::workspaces(wl_output* output) const {
  auto list = m_extWorkspaces->forOutput(output);
  m_workspaceState->applyOccupancy(list);
  return list;
}

std::vector<WorkspaceWindowAssignment> CompositorPlatform::workspaceWindowAssignments(wl_output* outputFilter) const {
  const auto name = connectorNameForOutput(outputFilter);
  // Only an explicit null filter requests all outputs. A removed output also has no connector name.
  if (outputFilter != nullptr && name.empty()) {
    return {};
  }
  auto windows = m_workspaceState->workspaceWindows(name);
  for (auto& window : windows) {
    std::tie(window.iconName, window.iconPixels) = m_toplevels.iconForIdentifier(window.windowId);
  }
  return windows;
}

bool CompositorPlatform::hasOnScreenOverlay(wl_output* outputFilter) const {
  const auto name = connectorNameForOutput(outputFilter);
  return (outputFilter == nullptr || !name.empty()) && m_workspaceState->hasOnScreenOverlay(name);
}

bool CompositorPlatform::cycleKeyboardLayout() const { return m_keyboard->cycleLayout(); }
std::optional<KeyboardLayoutState> CompositorPlatform::keyboardLayoutState() const { return m_keyboard->layoutState(); }
std::string CompositorPlatform::currentKeyboardLayoutName() const {
  return m_keyboard->currentLayoutName().value_or(std::string{});
}
std::vector<std::string> CompositorPlatform::keyboardLayoutNames() const {
  if (auto state = keyboardLayoutState()) {
    return std::move(state->names);
  }
  return {};
}
void CompositorPlatform::setKeyboardLayoutChangeCallback(ChangeCallback callback) {
  m_keyboard->setChangeCallback(std::move(callback));
}

bool CompositorPlatform::requestSessionExit() const {
  // Pollen's session menu already owns confirmation; Umbriel's prompt would ask twice.
  return m_runtime->requestAction("session-quit", {{"skip_confirmation", true}});
}
bool CompositorPlatform::setOutputPower(bool on) const { return m_runtime->requestAction(on ? "dpms-on" : "dpms-off"); }

bool CompositorPlatform::isOverviewOpen() const noexcept { return m_workspaceState->isOverviewOpen(); }
bool CompositorPlatform::closeOverview() const { return m_runtime->requestAction("overview-close"); }

void CompositorPlatform::notifyToplevelsChanged() {
  if (m_toplevelNotifyPending) {
    return;
  }
  m_toplevelNotifyPending = true;
  std::weak_ptr<int> weak = m_lifetime;
  DeferredCall::callLater([this, weak] {
    if (weak.expired()) {
      return;
    }
    dispatchToplevelsChanged();
  });
}
void CompositorPlatform::dispatchToplevelsChanged() {
  m_toplevelNotifyPending = false;
  if (m_toplevelChangeCallback) {
    m_toplevelChangeCallback();
  }
}
std::string CompositorPlatform::connectorNameForOutput(wl_output* output) const {
  if (output == nullptr) {
    return {};
  }
  if (const auto* info = m_wayland.findOutputByWl(output)) {
    return info->connectorName;
  }
  return {};
}
