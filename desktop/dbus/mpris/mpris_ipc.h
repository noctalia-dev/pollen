#pragma once

class IpcService;
class MprisService;

namespace mpris {

  // Binds the `media` pollen-desktop-ipc command (transport, player cycling, volume) to `service`.
  void registerIpc(IpcService& ipc, MprisService& service);

} // namespace mpris
