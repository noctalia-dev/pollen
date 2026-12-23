#include "dbus/network/inetwork_service.h"

#include "i18n/i18n.h"
#include "ipc/ipc_service.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "pollen-desktop-ipc/network_json.h"

#include <optional>

bool INetworkService::signIn(const std::string& activationToken) const {
  const auto& link = state();
  if (!available() || !link.connected || !link.portal || link.portal->uri.empty()) {
    return false;
  }
  return net::openInBrowser(link.portal->uri, activationToken, [] {
    notify::error(
        i18n::tr("notifications.internal.network"), i18n::tr("control-center.network.portal"),
        i18n::tr("control-center.network.portal-open-failed")
    );
  });
}

void INetworkService::registerIpc(IpcService& ipc, const WirelessFeedbackCallback& wirelessFeedback) {
  namespace wire = pollen::desktop::ipc::network;
  namespace cmd = pollen::desktop::ipc::cmd;
  ipc.bindRequest(cmd::networkSignIn, [this](const nlohmann::json&) -> IpcService::Result {
    if (!signIn()) {
      return std::unexpected("no network sign-in page available");
    }
    return {};
  });
  ipc.bindRequest(cmd::networkCheck, [this](const nlohmann::json&) -> IpcService::Result {
    if (!checkConnectivity()) {
      return std::unexpected("connectivity check unavailable");
    }
    return {};
  });
  ipc.bindRequest(cmd::networkStatus, [this](const nlohmann::json&) -> IpcService::Result {
    if (!available() || !hasStateSnapshot()) {
      return std::unexpected(wire::unavailable);
    }
    const auto& link = state();
    wire::Status status;
    switch (link.kind) {
    case NetworkConnectivity::Wired:
      status.kind = wire::wired;
      break;
    case NetworkConnectivity::Wireless:
      status.kind = wire::wifi;
      break;
    case NetworkConnectivity::Cellular:
      status.kind = wire::cellular;
      break;
    case NetworkConnectivity::Unknown:
    case NetworkConnectivity::None:
      break;
    }
    status.connected = link.connected;
    if (link.connected && link.portal) {
      status.signIn = link.portal->uri.empty() ? wire::SignIn::Manual : wire::SignIn::Browser;
    }
    status.checking = checkingConnectivity();
    status.connecting = link.resolving;
    status.ssid = link.ssid;
    status.interfaceName = link.interfaceName;
    status.ipv4 = link.ipv4;
    status.wirelessEnabled = link.wirelessEnabled;
    status.hotspot = link.hotspotActive;
    status.vpn = link.vpnConnected;
    addProfileStatus(status);
    return nlohmann::json(status);
  });
  ipc.bindRequest(cmd::networkSave, [this](const nlohmann::json& request) -> IpcService::Result {
    if (!available() || !hasStateSnapshot()) {
      return std::unexpected(wire::unavailable);
    }
    try {
      const auto edit = request.get<wire::Edit>();
      auto data = request;
      data.erase("cmd");
      if (edit.token.empty() || edit.token.size() > 64 || nlohmann::json(edit) != data) {
        return std::unexpected("invalid network edit");
      }
      if (auto result = saveProfile(edit); !result) {
        return std::unexpected(result.error());
      }
      return nlohmann::json::object();
    } catch (const nlohmann::json::exception&) {
      return std::unexpected("invalid network edit");
    }
  });

  auto setWifi = [this, wirelessFeedback](std::optional<bool> requested) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected(wire::unavailable);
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

  ipc.bind(pollen::desktop::cli::msg::wifiGet, [this](const IpcService::Args&) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected(wire::unavailable);
    }
    return state().wirelessEnabled;
  });

  ipc.bind(pollen::desktop::cli::msg::networkToggle, [this, setWifi](const IpcService::Args&) -> IpcService::Result {
    if (!hasStateSnapshot()) {
      return std::unexpected(wire::unavailable);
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
