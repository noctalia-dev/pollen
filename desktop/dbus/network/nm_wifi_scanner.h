#pragma once

#include "core/timer_manager.h"
#include "dbus/network/network_types.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class SystemBus;

namespace sdbus {
  class IProxy;
}

// Wi-Fi devices, their access points and scan state. Subscribes to each Wi-Fi device and calls
// `onChanged` when its access points, last scan or state move. `onScanTimeout` fires when a scan
// produced no LastScan update within the timeout.
class NmWifiScanner {
public:
  // `nm` is the owner's NetworkManager root proxy slot; it must outlive this object.
  NmWifiScanner(
      SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onChanged,
      std::function<void()> onScanTimeout
  );

  [[nodiscard]] const std::vector<AccessPointInfo>& accessPoints() const noexcept { return m_accessPoints; }
  [[nodiscard]] bool hotspotActive() const noexcept { return m_hotspotActive; }
  [[nodiscard]] bool scanning() const noexcept { return m_scanning; }

  // Drops device subscriptions, access points, scan state and in-flight replies.
  void clear();
  // Rebuilds the access point list (deduplicated by SSID) and the hotspot flag.
  void refresh(const std::function<void()>& onComplete);
  // Triggers a scan on every Wi-Fi device; results arrive via PropertiesChanged.
  void requestScan();
  // NetworkManager's WirelessEnabled moved.
  void wirelessEnabledChanged(bool enabled);

private:
  void ensureWifiDeviceSubscribed(const std::string& devicePath);
  void collectWifiDevices(
      const std::function<void(std::vector<std::string> devicePaths, std::int64_t lastScanBaseline)>& done
  );
  void finishRefreshAccessPoints(std::vector<AccessPointInfo>& aps, const std::function<void()>& onComplete);
  void beginScan(std::int64_t lastScanBaseline);
  void endScan();

  SystemBus& m_bus;
  const std::unique_ptr<sdbus::IProxy>& m_nm;
  std::function<void()> m_onChanged;
  std::function<void()> m_onScanTimeout;
  std::unordered_map<std::string, std::unique_ptr<sdbus::IProxy>> m_wifiDevices;
  std::vector<AccessPointInfo> m_accessPoints;
  bool m_hotspotActive = false; // a Wi-Fi device is running in access-point mode
  bool m_scanning = false;
  std::int64_t m_scanBaselineLastScan = 0;
  Timer m_scanTimeoutTimer;
  std::uint64_t m_scanGeneration = 0;
  std::shared_ptr<int> m_lifetimeToken = std::make_shared<int>(0);

  static constexpr std::chrono::seconds kScanTimeout = std::chrono::seconds(30);
};
