#pragma once

class ConfigService;
class IpcService;
class PipeWireService;

namespace pipewire_ipc {

  // Binds the speaker and microphone volume/mute commands to the default sink and source.
  void registerIpc(IpcService& ipc, const ConfigService& config, PipeWireService& service);

} // namespace pipewire_ipc
