#include "dbus/bluetooth/bluetooth_ipc.h"

#include "dbus/bluetooth/bluetooth_service.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/bluetooth_json.h"
#include "pollen-desktop-ipc/commands.h"

#include <algorithm>
#include <ranges>

namespace bluetooth {
  namespace {
    namespace wire = pollen::desktop::ipc::bluetooth;
    namespace cmd = pollen::desktop::ipc::cmd;
    using wire::Action;

    wire::Status snapshot(const BluetoothService& service) {
      const auto& state = service.state();
      wire::Status status{
          .active = state.address,
          .powered = state.powered,
          .discoverable = state.discoverable,
          .blocked = state.rfkillSoftBlocked
      };
      for (const auto& adapter : std::views::values(service.adapters())) {
        status.adapters.push_back({adapter.address, adapter.adapterName});
      }
      for (const auto& dev : service.devices()) {
        if (dev.paired) {
          status.devices.push_back(
              {dev.address, dev.alias, deviceGlyph(dev.kind), dev.connected, dev.connecting, dev.trusted,
               dev.hasBattery ? static_cast<int>(dev.batteryPercent) : -1}
          );
        }
      }
      return status;
    }

    IpcService::Result applyAction(BluetoothService& service, const wire::Request& request) {
      const auto& state = service.state();
      if (request.adapter.empty() || request.adapter != state.address) {
        return std::unexpected("Bluetooth adapter changed");
      }
      const auto action = request.action;
      if (action == Action::RenameAdapter || action == Action::RenameDevice) {
        if (!wire::validName(request.name)) {
          return std::unexpected("Invalid Bluetooth name");
        }
      } else if (!request.name.empty()) {
        return std::unexpected("Unexpected Bluetooth name");
      }
      if (request.device.empty()) {
        if (action == Action::Enable || action == Action::Disable) {
          service.setPowered(action == Action::Enable);
          return true;
        }
        if (action == Action::RenameAdapter) {
          return service.rename({}, request.name);
        }
        if (state.powered && action == Action::Scan) {
          service.startDiscovery();
          return true;
        }
        if (state.powered && (action == Action::Show || action == Action::Hide)) {
          service.setDiscoverable(action == Action::Show);
          return true;
        }
        return std::unexpected("Bluetooth adapter action unavailable");
      }
      // Resolve the address here so an open editor cannot act on another controller's pairing.
      const auto& devices = service.devices();
      const auto dev = std::ranges::find(devices, request.device, &BluetoothDeviceInfo::address);
      if (dev == devices.end() || !dev->paired) {
        return std::unexpected("Bluetooth device unavailable");
      }
      const auto path = dev->path;
      switch (action) {
      case Action::Connect:
        return state.powered && !dev->connecting && service.connect(path);
      case Action::Disconnect:
        return state.powered && service.disconnectDevice(path);
      case Action::RenameDevice:
        return service.rename(path, request.name);
      case Action::Forget:
        service.forget(path);
        return true;
      case Action::Trust:
      case Action::Untrust:
        service.setTrusted(path, action == Action::Trust);
        return true;
      default:
        return std::unexpected("Invalid Bluetooth device action");
      }
    }

  } // namespace

  void registerIpc(BluetoothService& service, IpcService& ipc, const std::function<void(bool)>& stateFeedback) {
    auto setBluetooth = [&service, stateFeedback](std::optional<bool> requested) -> IpcService::Result {
      if (!service.hasStateSnapshot()) {
        return std::unexpected("bluetooth state unavailable");
      }
      if (!service.state().adapterPresent) {
        return std::unexpected("bluetooth adapter unavailable");
      }
      const bool enabled = requested.value_or(!service.state().powered);
      if (service.state().powered != enabled) {
        service.setPowered(enabled);
        if (stateFeedback) {
          stateFeedback(enabled);
        }
      }
      return {};
    };

    ipc.bind(pollen::desktop::cli::msg::bluetoothEnable, [setBluetooth](const IpcService::Args&) {
      return setBluetooth(true);
    });
    ipc.bind(pollen::desktop::cli::msg::bluetoothDisable, [setBluetooth](const IpcService::Args&) {
      return setBluetooth(false);
    });
    ipc.bind(pollen::desktop::cli::msg::bluetoothToggle, [setBluetooth](const IpcService::Args&) {
      return setBluetooth(std::nullopt);
    });

    ipc.bind(pollen::desktop::cli::msg::bluetoothGet, [&service](const IpcService::Args&) -> IpcService::Result {
      if (!service.hasStateSnapshot()) {
        return std::unexpected("bluetooth state unavailable");
      }
      return service.state().powered;
    });

    ipc.bindRequest(cmd::bluetoothStatus, [&service](const nlohmann::json&) -> IpcService::Result {
      if (!service.hasStateSnapshot()) {
        return std::unexpected("Bluetooth state unavailable");
      }
      return snapshot(service);
    });
    ipc.bindRequest(cmd::bluetoothAction, [&service](const nlohmann::json& request) -> IpcService::Result {
      try {
        return applyAction(service, request.get<wire::Request>());
      } catch (const nlohmann::json::exception&) {
        return std::unexpected("Invalid Bluetooth action");
      }
    });
  }
} // namespace bluetooth
