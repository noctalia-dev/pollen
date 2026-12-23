#pragma once

#include <cstdint>
#include <string>

class Bar;
class CompositorPlatform;
class PanelManager;
class TrayMenu;

namespace tray {

  // An activation token for the tray item just clicked, tied to the surface the click came from; empty when the
  // compositor has no xdg-activation.
  std::string requestActivationToken(
      CompositorPlatform& platform, const PanelManager& panels, const TrayMenu& menu, const Bar& bar,
      std::uint32_t serial
  );

} // namespace tray
