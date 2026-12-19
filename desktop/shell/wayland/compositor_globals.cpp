#include "shell/wayland/compositor_globals.h"

#include <utility>

CompositorGlobals::CompositorGlobals(WaylandConnection& /*connection*/) {}

void CompositorGlobals::onGlobal(
    wl_registry* /*registry*/, std::uint32_t /*name*/, std::string_view /*interface*/, std::uint32_t /*version*/
) {}

void CompositorGlobals::releaseGlobals() {
  m_extWorkspaceManagerCallback = {};
  m_dwlIpcManagerCallback = {};
  m_kdeVirtualDesktopManagerCallback = {};
  m_hyprlandToplevelMappingManagerCallback = {};
}

void CompositorGlobals::setWorkspaceManagerCallbacks(
    std::function<void(ext_workspace_manager_v1*)> extWorkspace, std::function<void(zdwl_ipc_manager_v2*)> dwlIpc
) {
  m_extWorkspaceManagerCallback = std::move(extWorkspace);
  m_dwlIpcManagerCallback = std::move(dwlIpc);
}

void CompositorGlobals::setKdeVirtualDesktopManagerCallback(
    std::function<void(org_kde_plasma_virtual_desktop_management*)> callback
) {
  m_kdeVirtualDesktopManagerCallback = std::move(callback);
}

void CompositorGlobals::setHyprlandToplevelMappingManagerCallback(
    std::function<void(hyprland_toplevel_mapping_manager_v1*)> callback
) {
  m_hyprlandToplevelMappingManagerCallback = std::move(callback);
}
