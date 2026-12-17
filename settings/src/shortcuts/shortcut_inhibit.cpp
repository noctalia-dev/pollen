#include "shortcuts/shortcut_inhibit.h"

#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"

#include <wayland-client.h>

namespace pollen {
  void ShortcutInhibitManager::onGlobal(
      wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t
  ) {
    if (interface == "zwp_keyboard_shortcuts_inhibit_manager_v1" && !m_manager) {
      m_manager = static_cast<zwp_keyboard_shortcuts_inhibit_manager_v1*>(
          wl_registry_bind(registry, name, &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, 1)
      );
      m_name = name;
    }
  }

  void ShortcutInhibitManager::onGlobalRemove(std::uint32_t name) {
    if (name == m_name) {
      releaseGlobals();
    }
  }

  void ShortcutInhibitManager::releaseGlobals() {
    if (m_manager) {
      zwp_keyboard_shortcuts_inhibit_manager_v1_destroy(m_manager);
    }
    m_manager = nullptr;
    m_name = 0;
  }

  zwp_keyboard_shortcuts_inhibitor_v1* ShortcutInhibitManager::inhibit(wl_surface* surface, wl_seat* seat) const {
    if (!m_manager || !seat || !surface) {
      return nullptr;
    }
    return zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(m_manager, surface, seat);
  }
} // namespace pollen
