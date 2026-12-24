#pragma once

#include <cstdint>
#include <string>

class Bar;
class WaylandConnection;
class PanelManager;
class TrayMenu;

namespace tray {

  // An activation token for the tray item just clicked, tied to the surface the click came from; empty when the
  // compositor has no xdg-activation.
  std::string
  requestActivationToken(WaylandConnection& wayland, const PanelManager& panels, const TrayMenu& menu, const Bar& bar);

} // namespace tray
