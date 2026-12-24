#pragma once

#include "wayland/wayland_extension.h"
#include "wayland/wayland_seat.h"

#include <vector>

class PanelManager;
class WaylandConnection;
struct umbriel_overview_search_v1;

class OverviewSearch final : public WaylandExtension {
public:
  explicit OverviewSearch(WaylandConnection&) {}

  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;
  void setEnabled(bool enabled, PanelManager& panels);
  void onKeyboardEnter();

private:
  umbriel_overview_search_v1* m_search = nullptr;
  PanelManager* m_panels = nullptr;
  std::vector<KeyboardEvent> m_pending;
};
