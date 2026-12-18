#include "window/platform/decoration.h"

#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <wayland-client.h>

namespace pollen {
  void
  DecorationManager::onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t) {
    if (interface == "zxdg_decoration_manager_v1" && !m_manager) {
      m_manager = static_cast<zxdg_decoration_manager_v1*>(
          wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1)
      );
      m_name = name;
    }
  }
  void DecorationManager::onGlobalRemove(std::uint32_t name) {
    if (name == m_name) {
      releaseGlobals();
    }
  }
  void DecorationManager::releaseGlobals() {
    if (m_manager) {
      zxdg_decoration_manager_v1_destroy(m_manager);
    }
    m_manager = nullptr;
    m_name = 0;
  }
} // namespace pollen
