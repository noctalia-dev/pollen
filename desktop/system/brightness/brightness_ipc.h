#pragma once

#include "system/brightness/brightness_service.h"

#include <functional>

class CompositorPlatform;
class IpcService;
class WaylandConnection;

namespace brightness {

  struct IpcContext {
    BrightnessService& service;
    CompositorPlatform& platform;
    const WaylandConnection& wayland;
    std::function<void(const BrightnessDisplay*)> rescanForMissingControl;
    std::function<void(BrightnessService::BatchChangePhase)> onBatchChange;
  };

  void registerIpc(IpcService& ipc, IpcContext context);

} // namespace brightness
