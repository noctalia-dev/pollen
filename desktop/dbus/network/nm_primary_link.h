#pragma once

#include "dbus/network/network_types.h"

#include <functional>
#include <memory>
#include <string>

class SystemBus;

namespace sdbus {
  class IProxy;
}

// The connection NetworkManager reports as primary, its device and (for Wi-Fi) its access point.
// Rebinding follows PrimaryConnection, falling back to the best physical link mid-activation, and
// re-subscribes to each object; `onChanged` fires when one of them moves.
class NmPrimaryLink {
public:
  // `nm` is the owner's NetworkManager root proxy slot; it must outlive this object.
  NmPrimaryLink(SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onChanged);

  [[nodiscard]] const std::string& activeConnectionPath() const noexcept { return m_activeConnectionPath; }
  [[nodiscard]] const std::string& activeDevicePath() const noexcept { return m_activeDevicePath; }

  // Drops proxies, cached paths, rebind state and in-flight replies.
  void clear();
  // Async rebind pipeline. All proxy destruction happens in async reply context, never inside a
  // proxy's own signal handler.
  void requestRebind();
  // Fills the link fields of `seed` (kind, ssid, signal, addresses, ...) from the bound objects.
  // `vpnFromList` marks vpnActive when a VPN profile is active.
  void readState(NetworkState seed, bool vpnFromList, const std::function<void(NetworkState)>& onComplete);

private:
  // allowActivatedAsPrimary: when false (no NM PrimaryConnection yet), a fully
  // activated physical device must not be reported as the connected primary — it
  // may be a bridge/bond slave or a link that has not become the default route.
  // Only mid-activation links are surfaced (resolving state).
  void resolvePhysicalPrimary(
      bool allowActivatedAsPrimary, const std::function<void(std::string connectionPath, std::string devicePath)>& done
  );
  void adoptActiveConnection(const std::string& connectionPath, const std::string& devicePath);
  void rebindActiveDevice(const std::string& devicePath);
  void rebindActiveAccessPoint(const std::string& apPath);

  SystemBus& m_bus;
  const std::unique_ptr<sdbus::IProxy>& m_nm;
  std::function<void()> m_onChanged;
  std::unique_ptr<sdbus::IProxy> m_activeConnection;
  std::unique_ptr<sdbus::IProxy> m_activeDevice;
  std::unique_ptr<sdbus::IProxy> m_activeAp;
  std::string m_activeConnectionPath;
  std::string m_activeDevicePath;
  std::string m_activeApPath;
  bool m_rebindInFlight = false;
  bool m_rebindQueued = false;
  std::shared_ptr<int> m_lifetimeToken = std::make_shared<int>(0);
};
