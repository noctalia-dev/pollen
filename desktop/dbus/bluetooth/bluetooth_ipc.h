#pragma once

#include <functional>
class BluetoothService;
class IpcService;

namespace bluetooth {
  void registerIpc(BluetoothService& service, IpcService& ipc, const std::function<void(bool)>& stateFeedback);
}
