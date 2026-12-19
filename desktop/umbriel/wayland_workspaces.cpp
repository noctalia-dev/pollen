#include "umbriel/wayland_workspaces.h"

#include "umbriel/compositor_runtime.h"

WaylandWorkspaces::WaylandWorkspaces(compositors::CompositorRuntimeRegistry& /*runtimeRegistry*/) {}

WaylandWorkspaces::~WaylandWorkspaces() = default;

void WaylandWorkspaces::bindExtWorkspace(ext_workspace_manager_v1* /*manager*/) {}
void WaylandWorkspaces::bindKdeVirtualDesktop(org_kde_plasma_virtual_desktop_management* /*management*/) {}
void WaylandWorkspaces::bindDwlIpcWorkspace(zdwl_ipc_manager_v2* /*manager*/) {}
void WaylandWorkspaces::setOutputNameResolver(const std::function<std::string(wl_output*)>& /*resolver*/) {}
void WaylandWorkspaces::initialize() {}
void WaylandWorkspaces::onOutputAdded(wl_output* /*output*/) {}
void WaylandWorkspaces::onOutputRemoved(wl_output* /*output*/) {}

void WaylandWorkspaces::setActiveBackend(WorkspaceBackend* backend) { m_activeBackend = backend; }
void WaylandWorkspaces::notifyChanged() const {
  if (m_changeCallback) {
    m_changeCallback();
  }
}

void WaylandWorkspaces::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }
void WaylandWorkspaces::activate(const std::string& id) {
  if (m_activeBackend != nullptr) {
    m_activeBackend->activate(id);
  }
}
void WaylandWorkspaces::activateForOutput(wl_output* output, const std::string& id) {
  if (m_activeBackend != nullptr) {
    m_activeBackend->activateForOutput(output, id);
  }
}
void WaylandWorkspaces::activateForOutput(wl_output* output, const Workspace& workspace) {
  if (m_activeBackend != nullptr) {
    m_activeBackend->activateForOutput(output, workspace);
  }
}
void WaylandWorkspaces::cleanup() {}
int WaylandWorkspaces::pollFd() const noexcept { return -1; }
short WaylandWorkspaces::pollEvents() const noexcept { return 0; }
int WaylandWorkspaces::pollTimeoutMs() const noexcept { return -1; }
void WaylandWorkspaces::dispatchPoll(short /*revents*/) {}
const char* WaylandWorkspaces::backendName() const noexcept { return "umbriel"; }
std::unordered_map<std::string, std::vector<std::string>>
WaylandWorkspaces::appIdsByWorkspace(wl_output* /*output*/) const {
  return {};
}
TaskbarAssignmentMode WaylandWorkspaces::taskbarAssignmentMode() const noexcept {
  return TaskbarAssignmentMode::Generic;
}
std::unordered_map<std::uintptr_t, WorkspaceWindow> WaylandWorkspaces::
    assignTaskbarWindows(const std::vector<TaskbarWindowCandidate>& /*windows*/, wl_output* /*output*/) const {
  return {};
}
std::vector<WorkspaceWindow> WaylandWorkspaces::workspaceWindows(wl_output* /*output*/) const { return {}; }
std::vector<std::string> WaylandWorkspaces::openOverlayWorkspaceKeys(wl_output* /*output*/) const { return {}; }
void WaylandWorkspaces::focusWindow(const std::string& /*windowId*/) const {}
std::vector<Workspace> WaylandWorkspaces::all() const { return {}; }
std::vector<Workspace> WaylandWorkspaces::forOutput(wl_output* /*output*/) const { return {}; }
wl_output* WaylandWorkspaces::mangoIpcSelectedOutput() const { return nullptr; }
std::optional<std::pair<std::string, std::string>>
WaylandWorkspaces::mangoIpcFocusedClientOnOutput(wl_output* /*output*/) const {
  return std::nullopt;
}
wl_output* WaylandWorkspaces::dwlIpcSelectedOutput() const { return nullptr; }
std::optional<std::pair<std::string, std::string>>
WaylandWorkspaces::dwlIpcFocusedClientOnOutput(wl_output* /*output*/) const {
  return std::nullopt;
}
std::optional<std::string> WaylandWorkspaces::focusedWindowId() const { return std::nullopt; }
std::optional<std::string> WaylandWorkspaces::focusedExtToplevelIdentifier() const { return std::nullopt; }
bool WaylandWorkspaces::publishesExtToplevelIdentity() const noexcept { return false; }
