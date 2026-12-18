#pragma once

#include "wayland/wayland_extension.h"

struct zwp_keyboard_shortcuts_inhibit_manager_v1;
struct zwp_keyboard_shortcuts_inhibitor_v1;
struct wl_surface;
struct wl_seat;
class WaylandConnection;

namespace pollen {
  class ShortcutInhibitManager final : public WaylandExtension {
  public:
    explicit ShortcutInhibitManager(WaylandConnection&) {}

    void
    onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
    void onGlobalRemove(std::uint32_t name) override;
    void releaseGlobals() override;
    zwp_keyboard_shortcuts_inhibitor_v1* inhibit(wl_surface* surface, wl_seat* seat) const;

  private:
    zwp_keyboard_shortcuts_inhibit_manager_v1* m_manager = nullptr;
    std::uint32_t m_name = 0;
  };
} // namespace pollen
