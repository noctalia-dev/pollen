#include "umbriel/compositor_platform.h"

#include "core/deferred_call.h"
#include "shell/wayland/compositor_globals.h"
#include "shell/wayland/foreign_toplevels.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/output_power_globals.h"
#include "shell/wayland/output_probe.h"
#include "shell/wayland/shell_globals.h"
#include "umbriel/compositor_event_subscriptions.h"
#include "umbriel/compositor_runtime.h"
#include "umbriel/ext_workspace_backend.h"
#include "umbriel/umbriel_keyboard_backend.h"
#include "umbriel/umbriel_output_backend.h"
#include "umbriel/umbriel_runtime.h"
#include "umbriel/umbriel_workspace_backend.h"
#include "umbriel/wayland_workspaces.h"
#include "umbriel/workspace_alert_service.h"

#include <utility>

namespace compositors {

  class OutputPowerBackend {
  public:
    virtual ~OutputPowerBackend() = default;
    virtual bool setOutputPower(WaylandConnection& wayland, bool on) = 0;
  };

  class FocusedOutputBackend {
  public:
    virtual ~FocusedOutputBackend() = default;
    virtual std::optional<std::string> focusedOutputName() const = 0;
  };

} // namespace compositors

namespace {

  class UmbrielOutputPowerBackend final : public compositors::OutputPowerBackend {
  public:
    explicit UmbrielOutputPowerBackend(compositors::umbriel::UmbrielRuntime& runtime) : m_runtime(runtime) {}
    bool setOutputPower(WaylandConnection& /*wayland*/, bool on) override {
      return compositors::umbriel::setOutputPower(m_runtime, on);
    }

  private:
    compositors::umbriel::UmbrielRuntime& m_runtime;
  };

  class UmbrielFocusedOutputAdapter final : public compositors::FocusedOutputBackend {
  public:
    explicit UmbrielFocusedOutputAdapter(compositors::umbriel::UmbrielRuntime& runtime) : m_backend(runtime) {}
    std::optional<std::string> focusedOutputName() const override { return m_backend.focusedOutputName(); }

  private:
    UmbrielOutputBackend m_backend;
  };

  class UmbrielKeyboardAdapter final : public KeyboardLayoutBackend {
  public:
    explicit UmbrielKeyboardAdapter(compositors::umbriel::UmbrielRuntime& runtime) : m_backend(runtime) {}
    bool isAvailable() const noexcept override { return m_backend.isAvailable(); }
    bool cycleLayout() const override { return m_backend.cycleLayout(); }
    std::optional<KeyboardLayoutState> layoutState() const override { return m_backend.layoutState(); }
    std::optional<std::string> currentLayoutName() const override { return m_backend.currentLayoutName(); }
    void setChangeCallback(ChangeCallback callback) override { m_backend.setChangeCallback(std::move(callback)); }

  private:
    UmbrielKeyboardBackend m_backend;
  };

} // namespace

CompositorPlatform::CompositorPlatform(WaylandConnection& wayland)
    : m_wayland(wayland), m_shellGlobals(wayland.extension<ShellGlobals>()),
      m_toplevels(wayland.extension<ForeignToplevels>()), m_compositorGlobals(wayland.extension<CompositorGlobals>()),
      m_layerShell(wayland.extension<LayerShell>()),
      m_runtimeRegistry(std::make_unique<compositors::CompositorRuntimeRegistry>()),
      m_eventSubscriptions(std::make_unique<compositors::CompositorEventSubscriptions>(*m_runtimeRegistry)),
      m_workspaces(std::make_unique<WaylandWorkspaces>(*m_runtimeRegistry)),
      m_extWorkspaceBackend(std::make_unique<ExtWorkspaceBackend>()),
      m_workspaceMetadataBackend(std::make_unique<UmbrielWorkspaceBackend>(m_runtimeRegistry->umbriel())),
      m_outputPowerBackend(std::make_unique<UmbrielOutputPowerBackend>(m_runtimeRegistry->umbriel())),
      m_keyboardLayoutBackend(std::make_unique<UmbrielKeyboardAdapter>(m_runtimeRegistry->umbriel())) {
  m_focusedOutputBackends.push_back(std::make_unique<UmbrielFocusedOutputAdapter>(m_runtimeRegistry->umbriel()));
  m_compositorGlobals.setWorkspaceManagerCallbacks(
      [this](ext_workspace_manager_v1* manager) {
        if (auto* ext = dynamic_cast<ExtWorkspaceBackend*>(m_extWorkspaceBackend.get())) {
          ext->bindExtWorkspace(manager);
        }
      },
      {}
  );
}

CompositorPlatform::~CompositorPlatform() {
  m_compositorGlobals.setWorkspaceManagerCallbacks({}, {});
  m_workspaceChangeCallback = {};
  m_overviewChangeCallback = {};
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->setChangeCallback({});
    m_workspaceMetadataBackend->setWindowChangeCallback({});
    m_workspaceMetadataBackend->setOverviewChangeCallback({});
    m_workspaceMetadataBackend->cleanup();
  }
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->setChangeCallback({});
    m_extWorkspaceBackend->cleanup();
  }
}

void CompositorPlatform::initialize() {
  if (m_initialized) {
    return;
  }
  m_initialized = true;
  m_workspaces->initialize();
}

void CompositorPlatform::startKdeActiveWindow(SessionBus& /*bus*/) {}

void CompositorPlatform::cleanup() {
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->cleanup();
  }
  if (m_keyboardLayoutBackend != nullptr) {
    m_keyboardLayoutBackend->cleanup();
  }
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->cleanup();
  }
  if (m_workspaces != nullptr) {
    m_workspaces->cleanup();
  }
  m_outputProbe.reset();
}

wl_display* CompositorPlatform::display() const noexcept { return m_wayland.display(); }
bool CompositorPlatform::hasXdgShell() const noexcept { return m_wayland.hasXdgShell(); }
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
wl_output* CompositorPlatform::outputForSurface(wl_surface* surface) const noexcept {
  return m_wayland.outputForSurface(surface);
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

wl_output* CompositorPlatform::focusedInteractiveOutput(std::chrono::milliseconds /*pointerMaxAge*/) const {
  for (const auto& backend : m_focusedOutputBackends) {
    if (backend == nullptr) {
      continue;
    }
    if (const auto name = backend->focusedOutputName(); name.has_value()) {
      if (auto* out = resolveOutputName(*name)) {
        return out;
      }
    }
  }
  if (auto* surface = m_wayland.lastKeyboardSurface()) {
    if (auto* out = m_wayland.outputForSurface(surface)) {
      return out;
    }
  }
  return nullptr;
}

wl_output* CompositorPlatform::preferredInteractiveOutput(std::chrono::milliseconds pointerMaxAge) const {
  if (auto* out = focusedInteractiveOutput(pointerMaxAge)) {
    return out;
  }
  const auto& outs = m_wayland.outputs();
  return outs.empty() ? nullptr : outs.front().output;
}

void CompositorPlatform::probeFocusedOutput(std::function<void(wl_output*)> callback, std::chrono::milliseconds) {
  if (callback) {
    callback(preferredInteractiveOutput());
  }
}

bool CompositorPlatform::prefersOutputProbe() const noexcept { return false; }

std::optional<ActiveToplevel> CompositorPlatform::activeToplevel() const { return m_toplevels.activeToplevel(); }
wl_output* CompositorPlatform::activeToplevelOutput() const { return m_toplevels.activeToplevelOutput(); }
std::vector<std::string> CompositorPlatform::runningAppIds(wl_output* outputFilter) const {
  return m_toplevels.runningAppIds(outputFilter);
}
std::vector<ToplevelInfo> CompositorPlatform::windowsForApp(
    const std::string& idLower, const std::string& wmClassLower, wl_output* outputFilter
) const {
  return m_toplevels.windowsForApp(idLower, wmClassLower, outputFilter);
}
std::vector<ToplevelInfo> CompositorPlatform::windowsWithoutAppId(wl_output* outputFilter) const {
  return m_toplevels.windowsWithoutAppId(outputFilter);
}
std::vector<ToplevelInfo> CompositorPlatform::enrichedWindowsForApp(
    const std::string& idLower, const std::string& wmClassLower, wl_output* outputFilter
) const {
  return m_toplevels.windowsForApp(idLower, wmClassLower, outputFilter);
}
std::vector<ToplevelInfo> CompositorPlatform::enrichedWindowsWithoutAppId(wl_output* outputFilter) const {
  return m_toplevels.windowsWithoutAppId(outputFilter);
}
bool CompositorPlatform::hasExactWindowIdentity() const noexcept { return true; }
bool CompositorPlatform::containsWlrToplevelHandle(zwlr_foreign_toplevel_handle_v1* handle) const {
  return m_toplevels.containsWlrToplevelHandle(handle);
}
void CompositorPlatform::activateToplevel(zwlr_foreign_toplevel_handle_v1* handle) {
  m_toplevels.activateToplevel(handle);
}
void CompositorPlatform::activateToplevelForAppId(std::string_view) {}
void CompositorPlatform::activateToplevelInfo(const ToplevelInfo& window) {
  if (window.handle != nullptr) {
    m_toplevels.activateToplevel(window.handle);
  }
}
void CompositorPlatform::activateOrMinimizeToplevelInfo(const ToplevelInfo& window) { activateToplevelInfo(window); }
std::optional<WindowMinimizeState> CompositorPlatform::windowMinimizeState(const ToplevelInfo& window) const {
  if (m_workspaceMetadataBackend == nullptr) {
    return std::nullopt;
  }
  if (const auto id = compositorWindowIdForToplevelInfo(window)) {
    return m_workspaceMetadataBackend->windowMinimizeState(*id);
  }
  return std::nullopt;
}
bool CompositorPlatform::minimizeToplevelInfo(const ToplevelInfo& window) {
  if (m_workspaceMetadataBackend != nullptr) {
    if (const auto id = compositorWindowIdForToplevelInfo(window)) {
      return m_workspaceMetadataBackend->minimizeWindowById(*id);
    }
  }
  return window.handle != nullptr && m_toplevels.minimizeToplevel(window.handle);
}
std::optional<bool> CompositorPlatform::hasUnminimizedToplevels(wl_output*) const { return std::nullopt; }
void CompositorPlatform::closeToplevel(zwlr_foreign_toplevel_handle_v1* handle) { m_toplevels.closeToplevel(handle); }
void CompositorPlatform::closeToplevelInfo(const ToplevelInfo& window) {
  if (window.handle != nullptr) {
    m_toplevels.closeToplevel(window.handle);
  }
}
void CompositorPlatform::focusCompositorWindow(const std::string& windowId, bool warpPointer) const {
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->focusWindowById(windowId, warpPointer);
  }
}
void CompositorPlatform::prepareAppLaunchOnOutput(wl_output*) {}
void CompositorPlatform::moveToplevelToOutput(const ToplevelInfo&, wl_output*) {}
void CompositorPlatform::activateKdeWindow(const std::string&, const std::string&, const std::string&) {}

void CompositorPlatform::setToplevelChangeCallback(ChangeCallback callback) {
  m_toplevelChangeCallback = std::move(callback);
  m_toplevels.setChangeCallback([this] { notifyToplevelsChanged(); });
}
void CompositorPlatform::bindHyprlandToplevelMappingManager(hyprland_toplevel_mapping_manager_v1*) {}
void CompositorPlatform::syncHyprlandToplevelMappings() {}
std::optional<std::string> CompositorPlatform::compositorWindowIdForToplevel(zwlr_foreign_toplevel_handle_v1*) const {
  return std::nullopt;
}
std::optional<std::string> CompositorPlatform::compositorWindowIdForExtToplevel(ext_foreign_toplevel_handle_v1*) const {
  return std::nullopt;
}
std::optional<std::string> CompositorPlatform::compositorWindowIdForToplevelInfo(const ToplevelInfo& info) const {
  return info.extHandle != nullptr ? compositorWindowIdForExtToplevel(info.extHandle) : std::nullopt;
}
zwlr_foreign_toplevel_handle_v1* CompositorPlatform::toplevelHandleForCompositorWindowId(std::string_view) const {
  return nullptr;
}
bool CompositorPlatform::isCompositorWindowIdKnown(std::string_view windowId) const {
  return !windowId.empty() && extHandleForCompositorWindowId(windowId) != nullptr;
}
std::optional<std::string> CompositorPlatform::focusedCompositorWindowId() const {
  return m_workspaceMetadataBackend != nullptr ? m_workspaceMetadataBackend->focusedWindowId() : std::nullopt;
}
ext_foreign_toplevel_handle_v1* CompositorPlatform::extHandleForCompositorWindowId(std::string_view windowId) const {
  return m_toplevels.extHandleForIdentifier(windowId);
}
std::optional<std::string> CompositorPlatform::focusedExtToplevelIdentifier() const { return std::nullopt; }
bool CompositorPlatform::hasExactExtToplevelIdentity() const noexcept { return true; }

void CompositorPlatform::setWorkspaceChangeCallback(ChangeCallback callback) {
  m_workspaceChangeCallback = std::move(callback);
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->setChangeCallback(m_workspaceChangeCallback);
  }
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->setChangeCallback(m_workspaceChangeCallback);
  }
}
void CompositorPlatform::setOverviewChangeCallback(ChangeCallback callback) {
  m_overviewChangeCallback = std::move(callback);
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->setOverviewChangeCallback(m_overviewChangeCallback);
  }
}
void CompositorPlatform::activateWorkspace(const std::string& id) {
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->activate(id);
  }
}
void CompositorPlatform::activateWorkspace(wl_output* output, const std::string& id) {
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->activateForOutput(output, id);
  }
}
void CompositorPlatform::activateWorkspace(wl_output* output, const Workspace& workspace) {
  if (m_extWorkspaceBackend != nullptr) {
    m_extWorkspaceBackend->activateForOutput(output, workspace);
  }
}
std::size_t CompositorPlatform::addWorkspacePollFds(std::vector<pollfd>& fds) const {
  if (m_workspaceMetadataBackend != nullptr && m_workspaceMetadataBackend->pollFd() >= 0) {
    fds.push_back({m_workspaceMetadataBackend->pollFd(), m_workspaceMetadataBackend->pollEvents(), 0});
    return 1;
  }
  return 0;
}
int CompositorPlatform::workspacePollTimeoutMs() const noexcept {
  return m_workspaceMetadataBackend != nullptr ? m_workspaceMetadataBackend->pollTimeoutMs() : -1;
}
void CompositorPlatform::dispatchWorkspacePoll(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (m_workspaceMetadataBackend == nullptr) {
    return;
  }
  if (m_workspaceMetadataBackend->pollFd() < 0) {
    // No fd was added; still drive the reconnect timer without reading another source's pollfd.
    m_workspaceMetadataBackend->dispatchPoll(0);
    return;
  }
  if (startIdx < fds.size()) {
    m_workspaceMetadataBackend->dispatchPoll(fds[startIdx].revents);
  }
}
std::vector<Workspace> CompositorPlatform::workspaces() const {
  std::vector<Workspace> list =
      m_extWorkspaceBackend != nullptr ? m_extWorkspaceBackend->all() : std::vector<Workspace>{};
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->apply(list);
  }
  return list;
}
std::vector<Workspace> CompositorPlatform::workspaces(wl_output* output) const {
  std::vector<Workspace> list =
      m_extWorkspaceBackend != nullptr ? m_extWorkspaceBackend->forOutput(output) : std::vector<Workspace>{};
  if (m_workspaceMetadataBackend != nullptr) {
    m_workspaceMetadataBackend->apply(list, connectorNameForOutput(output));
  }
  return list;
}
std::unordered_map<std::string, std::vector<std::string>>
CompositorPlatform::appIdsByWorkspace(wl_output* outputFilter) const {
  return m_workspaceMetadataBackend != nullptr
      ? m_workspaceMetadataBackend->appIdsByWorkspace(connectorNameForOutput(outputFilter))
      : std::unordered_map<std::string, std::vector<std::string>>{};
}
std::vector<std::string> CompositorPlatform::workspaceDisplayKeys(wl_output* outputFilter) const {
  return m_workspaceMetadataBackend != nullptr
      ? m_workspaceMetadataBackend->workspaceKeys(connectorNameForOutput(outputFilter))
      : std::vector<std::string>{};
}
std::vector<WorkspaceWindowAssignment> CompositorPlatform::workspaceWindowAssignments(wl_output*) const { return {}; }
std::vector<std::string> CompositorPlatform::openOverlayWorkspaceKeys(wl_output*) const { return {}; }
bool CompositorPlatform::hasOnScreenOverlay(wl_output* outputFilter) const {
  return m_workspaceMetadataBackend != nullptr
      && m_workspaceMetadataBackend->hasOnScreenOverlay(connectorNameForOutput(outputFilter));
}
void CompositorPlatform::setWorkspaceAlertService(WorkspaceAlertService* service) noexcept {
  m_workspaceAlertService = service;
}
bool CompositorPlatform::isKnownWorkspaceAlertKey(std::string_view) const { return false; }
std::optional<std::string> CompositorPlatform::workspaceAlertKeyForWindow(std::string_view) const {
  return std::nullopt;
}
std::size_t CompositorPlatform::clearActiveWorkspaceAlerts(wl_output*) { return 0; }
std::size_t CompositorPlatform::clearActiveWorkspaceAlerts() { return 0; }
TaskbarAssignmentMode CompositorPlatform::taskbarAssignmentMode() const noexcept {
  return TaskbarAssignmentMode::Generic;
}
bool CompositorPlatform::supportsTaskbarWorkspaceGrouping() const noexcept { return true; }
std::unordered_map<std::uintptr_t, WorkspaceWindow>
CompositorPlatform::assignTaskbarWindows(const std::vector<TaskbarWindowCandidate>&, wl_output*) const {
  return {};
}

bool CompositorPlatform::cycleKeyboardLayout() const {
  return m_keyboardLayoutBackend != nullptr && m_keyboardLayoutBackend->cycleLayout();
}
bool CompositorPlatform::hasKeyboardLayoutBackend() const noexcept { return m_keyboardLayoutBackend != nullptr; }
std::optional<KeyboardLayoutState> CompositorPlatform::keyboardLayoutState() const {
  return m_keyboardLayoutBackend != nullptr ? m_keyboardLayoutBackend->layoutState() : std::nullopt;
}
std::string CompositorPlatform::currentKeyboardLayoutName() const {
  if (const auto name =
          m_keyboardLayoutBackend != nullptr ? m_keyboardLayoutBackend->currentLayoutName() : std::nullopt) {
    return *name;
  }
  return {};
}
std::vector<std::string> CompositorPlatform::keyboardLayoutNames() const {
  if (const auto s = keyboardLayoutState()) {
    return s->names;
  }
  return {};
}
void CompositorPlatform::setKeyboardLayoutChangeCallback(ChangeCallback callback) {
  m_keyboardLayoutChangeCallback = std::move(callback);
  if (m_keyboardLayoutBackend != nullptr) {
    m_keyboardLayoutBackend->setChangeCallback(m_keyboardLayoutChangeCallback);
  }
}
void CompositorPlatform::addKeyboardLayoutPollFds(std::vector<pollfd>& fds) const {
  if (m_keyboardLayoutBackend != nullptr && m_keyboardLayoutBackend->pollFd() >= 0) {
    fds.push_back({m_keyboardLayoutBackend->pollFd(), m_keyboardLayoutBackend->pollEvents(), 0});
  }
}
void CompositorPlatform::dispatchKeyboardLayoutPoll(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (m_keyboardLayoutBackend != nullptr && m_keyboardLayoutBackend->pollFd() >= 0 && startIdx < fds.size()) {
    m_keyboardLayoutBackend->dispatchPoll(fds[startIdx].revents);
  }
}

bool CompositorPlatform::requestSessionExit() const {
  return m_runtimeRegistry->umbriel().requestAction("session-quit");
}
bool CompositorPlatform::setOutputPower(bool on) const {
  m_lastRequestedOutputPowerState = on;
  return m_outputPowerBackend != nullptr && m_outputPowerBackend->setOutputPower(m_wayland, on);
}
std::unordered_map<std::string, bool> CompositorPlatform::outputPowerStates() const { return {}; }
bool CompositorPlatform::shouldSuppressLockTransition() const { return false; }
void CompositorPlatform::setOutputPowerChangeCallback(const ChangeCallback&) {}

bool CompositorPlatform::tracksOverviewState() const noexcept {
  return m_workspaceMetadataBackend != nullptr && m_workspaceMetadataBackend->canTrackOverviewState();
}
bool CompositorPlatform::hasOverviewState() const noexcept {
  return m_workspaceMetadataBackend != nullptr && m_workspaceMetadataBackend->hasOverviewState();
}
bool CompositorPlatform::isOverviewOpen() const noexcept {
  return m_workspaceMetadataBackend != nullptr && m_workspaceMetadataBackend->isOverviewOpen();
}
bool CompositorPlatform::closeOverview() const { return m_runtimeRegistry->umbriel().requestAction("overview-close"); }

compositors::umbriel::UmbrielRuntime& CompositorPlatform::umbrielRuntime() noexcept {
  return m_runtimeRegistry->umbriel();
}
const compositors::umbriel::UmbrielRuntime& CompositorPlatform::umbrielRuntime() const noexcept {
  return m_runtimeRegistry->umbriel();
}

void CompositorPlatform::bindExtWorkspace(ext_workspace_manager_v1*) {}
void CompositorPlatform::bindKdeVirtualDesktop(org_kde_plasma_virtual_desktop_management*) {}
void CompositorPlatform::bindDwlIpcWorkspace(zdwl_ipc_manager_v2*) {}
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
bool CompositorPlatform::syncLabwcMetadata() const { return false; }
void CompositorPlatform::onOutputAdded(wl_output*) {}
void CompositorPlatform::onOutputRemoved(wl_output*) {}
wl_output* CompositorPlatform::resolveOutputName(const std::string& outputName) const {
  for (const auto& output : m_wayland.outputs()) {
    if (output.connectorName == outputName) {
      return output.output;
    }
  }
  return nullptr;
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
std::vector<CompositorPlatform::WorkspaceModelSnapshot> CompositorPlatform::workspaceModelSnapshot() const {
  return {};
}
bool CompositorPlatform::sameWorkspaceModelSnapshot(
    const std::vector<WorkspaceModelSnapshot>&, const std::vector<WorkspaceModelSnapshot>&
) {
  return true;
}
bool CompositorPlatform::extToplevelIsLive(const ext_foreign_toplevel_handle_v1*) const { return true; }
