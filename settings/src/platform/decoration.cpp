#include "platform/decoration.h"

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

  ServerDecoration::ServerDecoration(std::function<void()> changed) : m_changed(std::move(changed)) {}

  void ServerDecoration::attach(DecorationManager& extension, xdg_toplevel* role) {
    if (!extension.manager()) {
      return;
    }
    m_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(extension.manager(), role);
    static const zxdg_toplevel_decoration_v1_listener listener{
        .configure = [](void* data, zxdg_toplevel_decoration_v1*, std::uint32_t mode) {
          auto& self = *static_cast<ServerDecoration*>(data);
          self.m_active = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
          self.m_changed();
        }
    };
    zxdg_toplevel_decoration_v1_add_listener(m_decoration, &listener, this);
    zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  }

  void ServerDecoration::detach() {
    if (m_decoration) {
      zxdg_toplevel_decoration_v1_destroy(m_decoration);
    }
    m_decoration = nullptr;
  }
} // namespace pollen
