#pragma once

class ConfigService;
class EasyEffectsService;
class IpcService;
class PipeWireService;

namespace pipewire_ipc {

  void registerIpc(IpcService& ipc, const ConfigService& config, PipeWireService& service, EasyEffectsService* effects);

} // namespace pipewire_ipc
