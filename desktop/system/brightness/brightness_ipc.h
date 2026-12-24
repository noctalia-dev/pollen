#pragma once

#include "system/brightness/brightness_service.h"

#include <functional>

namespace umbriel {
  class DesktopState;
}
class IpcService;
class WaylandConnection;

namespace brightness {

  struct IpcContext {
    BrightnessService& service;
    const umbriel::DesktopState& platform;
    WaylandConnection& wayland;
    std::function<void(const BrightnessDisplay*)> rescanForMissingControl;
    std::function<void(BrightnessService::BatchChangePhase)> onBatchChange;
  };

  void registerIpc(IpcService& ipc, IpcContext context);

} // namespace brightness
