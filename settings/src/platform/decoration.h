#pragma once

#include "wayland/wayland_extension.h"

#include <functional>

struct xdg_toplevel;
struct zxdg_decoration_manager_v1;
struct zxdg_toplevel_decoration_v1;
class WaylandConnection;

namespace pollen {
  class DecorationManager final : public WaylandExtension {
  public:
    explicit DecorationManager(WaylandConnection&) {}
    void
    onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
    void onGlobalRemove(std::uint32_t name) override;
    void releaseGlobals() override;
    zxdg_decoration_manager_v1* manager() const { return m_manager; }

  private:
    zxdg_decoration_manager_v1* m_manager = nullptr;
    std::uint32_t m_name = 0;
  };

  // Asks the compositor to draw the title bar and follows what it decides.
  class ServerDecoration {
  public:
    explicit ServerDecoration(std::function<void()> changed);
    void attach(DecorationManager& extension, xdg_toplevel* role);
    void detach();
    bool active() const { return m_active; }

  private:
    std::function<void()> m_changed;
    zxdg_toplevel_decoration_v1* m_decoration = nullptr;
    bool m_active = false;
  };
} // namespace pollen
