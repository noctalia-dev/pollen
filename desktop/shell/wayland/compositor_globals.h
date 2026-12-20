#pragma once

#include "wayland/wayland_extension.h"

#include <functional>

class WaylandConnection;
struct ext_workspace_manager_v1;

// Workspace manager (ext-workspace-v1) handed to CompositorPlatform. The bound manager goes to the
// callback, which takes ownership; without a callback it is destroyed at once, so install it before connect().
class CompositorGlobals final : public WaylandExtension {
public:
  explicit CompositorGlobals(WaylandConnection& connection);

  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;

  void setWorkspaceManagerCallback(std::function<void(ext_workspace_manager_v1*)> extWorkspace);

  bool hasExtWorkspaceManager() const noexcept { return m_hasExtWorkspaceGlobal; }

private:
  bool m_hasExtWorkspaceGlobal = false;
  std::function<void(ext_workspace_manager_v1*)> m_extWorkspaceManagerCallback;
};
