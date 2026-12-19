#include "shell/wayland/compositor_globals.h"

#include "ext-workspace-v1-client-protocol.h"

#include <algorithm>
#include <utility>

namespace {
  constexpr std::uint32_t kExtWorkspaceManagerVersion = 1;
} // namespace

CompositorGlobals::CompositorGlobals(WaylandConnection& /*connection*/) {}

void CompositorGlobals::onGlobal(
    wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version
) {
  if (interface == ext_workspace_manager_v1_interface.name) {
    m_hasExtWorkspaceGlobal = true;
    if (m_extWorkspaceManagerCallback) {
      const auto bindVersion = std::min(version, kExtWorkspaceManagerVersion);
      auto* manager = static_cast<ext_workspace_manager_v1*>(
          wl_registry_bind(registry, name, &ext_workspace_manager_v1_interface, bindVersion)
      );
      m_extWorkspaceManagerCallback(manager);
    }
  }
}

void CompositorGlobals::releaseGlobals() {
  m_hasExtWorkspaceGlobal = false;
  if (m_extWorkspaceManagerCallback) {
    m_extWorkspaceManagerCallback(nullptr);
  }
}

void CompositorGlobals::setWorkspaceManagerCallback(std::function<void(ext_workspace_manager_v1*)> extWorkspace) {
  m_extWorkspaceManagerCallback = std::move(extWorkspace);
}
