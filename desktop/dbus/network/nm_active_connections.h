#pragma once

#include "dbus/network/network_types.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

class SystemBus;

namespace sdbus {
  class IProxy;
}

// VPN profiles plus the flags derived from one pass over NetworkManager's active connections
// (any VPN connected, any cellular link up). Watches each VPN active connection and calls
// `onActiveStateChanged` when its state moves, since that does not always move PrimaryConnection.
class NmActiveConnections {
public:
  // `nm` is the owner's NetworkManager root proxy slot; it must outlive this object.
  NmActiveConnections(
      SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onActiveStateChanged
  );

  [[nodiscard]] const std::vector<VpnConnectionInfo>& vpnConnections() const noexcept { return m_vpnConnections; }
  [[nodiscard]] bool anyVpnConnected() const noexcept { return m_anyVpnConnected; }
  [[nodiscard]] bool anyCellularActive() const noexcept { return m_anyCellularActive; }

  // Drops watchers, cached state and in-flight replies.
  void clear();
  void refresh(const std::function<void()>& onComplete);

private:
  // Called from async reply context only, never from a watcher's own signal handler.
  void reconcileVpnActiveWatchers(const std::set<std::string>& activePaths);

  SystemBus& m_bus;
  const std::unique_ptr<sdbus::IProxy>& m_nm;
  std::function<void()> m_onActiveStateChanged;
  std::unordered_map<std::string, std::unique_ptr<sdbus::IProxy>> m_vpnActiveWatchers;
  std::vector<VpnConnectionInfo> m_vpnConnections;
  bool m_anyVpnConnected = false;
  bool m_anyCellularActive = false;
  std::shared_ptr<int> m_lifetimeToken = std::make_shared<int>(0);
};
