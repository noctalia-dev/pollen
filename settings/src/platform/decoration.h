#pragma once

#include "wayland/wayland_extension.h"

struct zxdg_decoration_manager_v1;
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
} // namespace pollen
