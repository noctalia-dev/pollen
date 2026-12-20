#include "dbus/network/inetwork_service.h"

#include "ipc/ipc_service.h"

#include <optional>

void INetworkService::registerIpc(IpcService& ipc, const WirelessFeedbackCallback& wirelessFeedback) {
  auto setWifi = [this, wirelessFeedback](std::optional<bool> requested) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected("network state unavailable");
    }
    const bool enabled = requested.value_or(!state().wirelessEnabled);
    if (state().wirelessEnabled != enabled) {
      setWirelessEnabled(enabled);
      if (wirelessFeedback) {
        wirelessFeedback(enabled);
      }
    }
    return {};
  };

  ipc.bind(pollen::desktop::cli::msg::wifiEnable, [setWifi](const IpcService::Args&) { return setWifi(true); });
  ipc.bind(pollen::desktop::cli::msg::wifiDisable, [setWifi](const IpcService::Args&) { return setWifi(false); });
  ipc.bind(pollen::desktop::cli::msg::wifiToggle, [setWifi](const IpcService::Args&) { return setWifi(std::nullopt); });

  ipc.bind(pollen::desktop::cli::msg::wifiStatus, [this](const IpcService::Args&) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected("network state unavailable");
    }
    return state().wirelessEnabled;
  });

  ipc.bind(pollen::desktop::cli::msg::networkToggle, [this, setWifi](const IpcService::Args&) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected("network state unavailable");
    }
    const NetworkState& s = state();
    // Drop whatever is up, otherwise bring back whichever transport can come up.
    if (s.kind == NetworkConnectivity::Wireless && (s.connected || s.resolving)) {
      return setWifi(false);
    }
    if (s.kind == NetworkConnectivity::Wired && (s.connected || s.resolving)) {
      disconnect();
      return {};
    }
    if (s.kind == NetworkConnectivity::Cellular && (s.connected || s.resolving)) {
      if (!deactivateCellularConnection()) {
        return std::unexpected("failed to disconnect the cellular connection");
      }
      return {};
    }
    if (!s.wirelessEnabled) {
      return setWifi(true);
    }
    if (canActivateWiredConnection()) {
      if (!activateWiredConnection()) {
        return std::unexpected("failed to activate the wired connection");
      }
      return {};
    }
    if (canActivateCellularConnection()) {
      if (!activateCellularConnection()) {
        return std::unexpected("failed to activate the cellular connection");
      }
      return {};
    }
    return std::unexpected("nothing to toggle (Wi-Fi is on and no wired or cellular connection is available)");
  });
}
