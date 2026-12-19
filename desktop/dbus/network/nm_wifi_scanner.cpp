#include "dbus/network/nm_wifi_scanner.h"

#include "core/log.h"
#include "dbus/network/network_manager_security.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/system_bus.h"

#include <algorithm>
#include <sdbus-c++/IProxy.h>

using namespace nm_dbus;

namespace {

  constexpr Logger kLog("network");

  struct DeviceAccessPointsState {
    std::vector<AccessPointInfo> aps;
    int pendingDevices = 0;
  };

  struct AccessPointBatchState {
    std::vector<AccessPointInfo> aps;
    int pendingAps = 0;
  };

  struct WifiDeviceScan {
    std::vector<std::string> devicePaths;
    std::int64_t lastScanBaseline = 0;
    int pending = 0;
    std::function<void(std::vector<std::string>, std::int64_t)> done;
  };

} // namespace

NmWifiScanner::NmWifiScanner(
    SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onChanged,
    std::function<void()> onScanTimeout
)
    : m_bus(bus), m_nm(nm), m_onChanged(std::move(onChanged)), m_onScanTimeout(std::move(onScanTimeout)) {}

void NmWifiScanner::clear() {
  m_lifetimeToken = std::make_shared<int>(0);
  m_wifiDevices.clear();
  m_accessPoints.clear();
  m_hotspotActive = false;
  endScan();
  m_scanBaselineLastScan = 0;
  ++m_scanGeneration;
}

void NmWifiScanner::wirelessEnabledChanged(bool enabled) {
  ++m_scanGeneration;
  if (!enabled) {
    endScan();
    return;
  }
  // NM powered the radio on but the wifi device is still transitioning
  // out of Unavailable, so calling RequestScan now would be rejected.
  // NM starts its own scan as soon as the device reaches Disconnected;
  // just mark ourselves scanning and snapshot LastScan so the device
  // PropertiesChanged watcher clears the flag when the scan finishes.
  const std::uint64_t generation = m_scanGeneration;
  collectWifiDevices([this, generation](const std::vector<std::string>& devicePaths, std::int64_t lastScanBaseline) {
    if (devicePaths.empty() || generation != m_scanGeneration) {
      return;
    }
    beginScan(lastScanBaseline);
    m_onChanged();
  });
}

void NmWifiScanner::requestScan() {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  const std::uint64_t generation = ++m_scanGeneration;
  collectWifiDevices([this, lifetimeToken,
                      generation](const std::vector<std::string>& devicePaths, std::int64_t lastScanBaseline) {
    if (generation != m_scanGeneration) {
      return;
    }
    auto scanStarted = std::make_shared<bool>(false);
    for (const auto& devicePath : devicePaths) {
      try {
        auto device = std::shared_ptr<sdbus::IProxy>(
            sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{devicePath})
        );
        const std::map<std::string, sdbus::Variant> options;
        device->callMethodAsync("RequestScan")
            .onInterface(kNmDeviceWirelessInterface)
            .withArguments(options)
            .uponReplyInvoke([this, lifetimeToken, device, devicePath, lastScanBaseline, generation,
                              scanStarted](std::optional<sdbus::Error> err) {
              if (lifetimeToken.expired() || generation != m_scanGeneration) {
                return;
              }
              if (err.has_value()) {
                kLog.debug("RequestScan failed on {}: {}", devicePath, err->what());
                return;
              }
              if (!*scanStarted) {
                *scanStarted = true;
                beginScan(lastScanBaseline);
                m_onChanged();
              }
            });
      } catch (const sdbus::Error& e) {
        kLog.debug("RequestScan dispatch failed on {}: {}", devicePath, e.what());
      }
    }
  });
}

void NmWifiScanner::ensureWifiDeviceSubscribed(const std::string& devicePath) {
  if (m_wifiDevices.contains(devicePath)) {
    return;
  }
  try {
    auto proxy = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{devicePath});
    proxy->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this](
                  const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                  const std::vector<std::string>& /*invalidatedProperties*/
              ) {
          if (interfaceName == kNmDeviceWirelessInterface) {
            if (auto it = changedProperties.find("LastScan"); it != changedProperties.end()) {
              try {
                const auto lastScan = it->second.get<std::int64_t>();
                // NM resets LastScan to -1 when the device goes unavailable.
                if (m_scanning && (lastScan < 0 || lastScan > m_scanBaselineLastScan)) {
                  endScan();
                }
              } catch (const sdbus::Error&) {
              }
            }
            if (changedProperties.contains("AccessPoints") || changedProperties.contains("LastScan")) {
              m_onChanged();
            }
          } else if (interfaceName == kNmDeviceInterface && changedProperties.contains("State")) {
            m_onChanged();
          }
        });
    m_wifiDevices.emplace(devicePath, std::move(proxy));
  } catch (const sdbus::Error& e) {
    kLog.debug("wifi device subscribe failed {}: {}", devicePath, e.what());
  }
}

void NmWifiScanner::collectWifiDevices(
    const std::function<void(std::vector<std::string> devicePaths, std::int64_t lastScanBaseline)>& done
) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("GetDevices")
        .onInterface(kNmInterface)
        .uponReplyInvoke([this, lifetimeToken,
                          done](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             const std::vector<sdbus::ObjectPath>& devices
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value() || devices.empty()) {
            done({}, 0);
            return;
          }

          auto scan = std::make_shared<WifiDeviceScan>();
          scan->pending = static_cast<int>(devices.size());
          scan->done = done;

          for (const auto& devicePath : devices) {
            try {
              auto device =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, devicePath));
              const std::string& devicePathStr{devicePath};
              // GetAll on the wireless interface succeeds only for wifi devices.
              device->callMethodAsync("GetAll")
                  .onInterface(kPropertiesInterface)
                  .withArguments(kNmDeviceWirelessInterface)
                  .uponReplyInvoke(
                      [lifetimeToken, device, scan, devicePathStr](
                          std::optional<sdbus::Error> wifiErr, // NOLINT(performance-unnecessary-value-param)

                          std::map<std::string, sdbus::Variant> properties
                      ) {
                        if (lifetimeToken.expired()) {
                          return;
                        }
                        std::uint32_t mode = 0U;
                        if (!wifiErr.has_value()) {
                          if (auto it = properties.find("Mode"); it != properties.end()) {
                            try {
                              mode = it->second.get<std::uint32_t>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                        }
                        // A device running a hotspot cannot scan.
                        if (!wifiErr.has_value() && mode != kNm80211ModeAp) {
                          scan->devicePaths.push_back(devicePathStr);
                          if (auto it = properties.find("LastScan"); it != properties.end()) {
                            try {
                              scan->lastScanBaseline = std::max(scan->lastScanBaseline, it->second.get<std::int64_t>());
                            } catch (const sdbus::Error&) {
                            }
                          }
                        }
                        if (--scan->pending == 0 && scan->done) {
                          scan->done(std::move(scan->devicePaths), scan->lastScanBaseline);
                        }
                      }
                  );
            } catch (const sdbus::Error&) {
              if (--scan->pending == 0 && scan->done) {
                scan->done(std::move(scan->devicePaths), scan->lastScanBaseline);
              }
            }
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("collectWifiDevices dispatch failed: {}", e.what());
    done({}, 0);
  }
}

void NmWifiScanner::refresh(const std::function<void()>& onComplete) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("GetDevices")
        .onInterface(kNmInterface)
        .uponReplyInvoke([this, lifetimeToken,
                          onComplete](std::optional<sdbus::Error> err, const std::vector<sdbus::ObjectPath>& devices) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.debug("refreshAccessPoints GetDevices failed: {}", err->what());
            onComplete();
            return;
          }

          m_hotspotActive = false;
          if (devices.empty()) {
            m_accessPoints.clear();
            onComplete();
            return;
          }

          // One slot per device; non-WiFi devices decrement immediately without contributing APs.
          const int totalDevices = static_cast<int>(devices.size());
          auto deviceState = std::make_shared<DeviceAccessPointsState>();
          deviceState->pendingDevices = totalDevices;

          for (const auto& devicePath : devices) {
            try {
              auto device =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, devicePath));
              // GetAll on DBus.Properties with the wireless interface arg: succeeds only for
              // WiFi devices and also gives us ActiveAccessPoint — no sync reads needed.
              device->callMethodAsync("GetAll")
                  .onInterface(kPropertiesInterface)
                  .withArguments(kNmDeviceWirelessInterface)
                  .uponReplyInvoke([this, lifetimeToken, device, deviceState, devicePath, onComplete](
                                       std::optional<sdbus::Error>
                                           wifiErr, // NOLINT(performance-unnecessary-value-param)

                                       std::map<std::string, sdbus::Variant> wifiProps
                                   ) {
                    if (lifetimeToken.expired()) {
                      return;
                    }
                    if (wifiErr.has_value()) {
                      // Not a WiFi device — just decrement and possibly finish.
                      if (--deviceState->pendingDevices == 0) {
                        finishRefreshAccessPoints(deviceState->aps, onComplete);
                      }
                      return;
                    }

                    // WiFi device confirmed. Subscribe for scan/state signals.
                    ensureWifiDeviceSubscribed(devicePath);

                    std::string activeApPath;
                    if (auto it = wifiProps.find("ActiveAccessPoint"); it != wifiProps.end()) {
                      try {
                        activeApPath = it->second.get<sdbus::ObjectPath>();
                      } catch (const sdbus::Error&) {
                      }
                    }

                    std::uint32_t mode = 0U;
                    if (auto it = wifiProps.find("Mode"); it != wifiProps.end()) {
                      try {
                        mode = it->second.get<std::uint32_t>();
                      } catch (const sdbus::Error&) {
                      }
                    }
                    if (mode == kNm80211ModeAp) {
                      // A device running a hotspot lists only its own access point.
                      m_hotspotActive = true;
                      if (--deviceState->pendingDevices == 0) {
                        finishRefreshAccessPoints(deviceState->aps, onComplete);
                      }
                      return;
                    }

                    device->callMethodAsync("GetAccessPoints")
                        .onInterface(kNmDeviceWirelessInterface)
                        .uponReplyInvoke(
                            [this, lifetimeToken, device, deviceState, devicePath, activeApPath, onComplete](
                                std::optional<sdbus::Error> apErr, // NOLINT(performance-unnecessary-value-param)
                                const std::vector<sdbus::ObjectPath>& apPaths
                            ) {
                              if (lifetimeToken.expired()) {
                                return;
                              }
                              if (apErr.has_value() || apPaths.empty()) {
                                if (--deviceState->pendingDevices == 0) {
                                  finishRefreshAccessPoints(deviceState->aps, onComplete);
                                }
                                return;
                              }

                              const int pendingAps = static_cast<int>(apPaths.size());
                              auto apState = std::make_shared<AccessPointBatchState>();
                              apState->pendingAps = pendingAps;

                              for (const auto& apPath : apPaths) {
                                try {
                                  auto ap = std::shared_ptr<sdbus::IProxy>(
                                      sdbus::createProxy(m_bus.connection(), kNmBusName, apPath)
                                  );
                                  ap->callMethodAsync("GetAll")
                                      .onInterface(kPropertiesInterface)
                                      .withArguments(kNmAccessPointInterface)
                                      .uponReplyInvoke([this, lifetimeToken, ap, deviceState, apState, devicePath,
                                                        activeApPath, apPath, onComplete](
                                                           std::optional<sdbus::Error>
                                                               propErr, // NOLINT(performance-unnecessary-value-param)

                                                           std::map<std::string, sdbus::Variant> properties
                                                       ) {
                                        if (lifetimeToken.expired()) {
                                          return;
                                        }
                                        if (!propErr.has_value()) {
                                          AccessPointInfo info;
                                          info.path = apPath;
                                          info.devicePath = devicePath;
                                          info.active = !activeApPath.empty() && apPath == activeApPath;
                                          if (auto ssidIt = properties.find("Ssid"); ssidIt != properties.end()) {
                                            try {
                                              const auto ssidBytes = ssidIt->second.get<std::vector<std::uint8_t>>();
                                              info.ssid.assign(ssidBytes.begin(), ssidBytes.end());
                                            } catch (const sdbus::Error&) {
                                            }
                                          }
                                          if (auto strengthIt = properties.find("Strength");
                                              strengthIt != properties.end()) {
                                            try {
                                              info.strength = strengthIt->second.get<std::uint8_t>();
                                            } catch (const sdbus::Error&) {
                                            }
                                          }
                                          const auto wpaFlags = [&properties] {
                                            if (auto wpaFlagsIt = properties.find("WpaFlags");
                                                wpaFlagsIt != properties.end()) {
                                              try {
                                                return wpaFlagsIt->second.get<std::uint32_t>();
                                              } catch (const sdbus::Error&) {
                                                return 0U;
                                              }
                                            }
                                            return 0U;
                                          }();
                                          const auto rsnFlags = [&properties] {
                                            if (auto rsnFlagsIt = properties.find("RsnFlags");
                                                rsnFlagsIt != properties.end()) {
                                              try {
                                                return rsnFlagsIt->second.get<std::uint32_t>();
                                              } catch (const sdbus::Error&) {
                                                return 0U;
                                              }
                                            }
                                            return 0U;
                                          }();
                                          info.secured =
                                              (wpaFlags != k_nm80211ApSecNone) || (rsnFlags != k_nm80211ApSecNone);
                                          info.keyManagement = network_manager_security::keyManagementFor(rsnFlags);
                                          if (!info.ssid.empty()) {
                                            apState->aps.push_back(std::move(info));
                                          }
                                        }
                                        if (--apState->pendingAps == 0) {
                                          for (auto& apInfo : apState->aps) {
                                            deviceState->aps.push_back(std::move(apInfo));
                                          }
                                          if (--deviceState->pendingDevices == 0) {
                                            finishRefreshAccessPoints(deviceState->aps, onComplete);
                                          }
                                        }
                                      });
                                } catch (const sdbus::Error&) {
                                  if (--apState->pendingAps == 0) {
                                    for (auto& apInfo : apState->aps) {
                                      deviceState->aps.push_back(std::move(apInfo));
                                    }
                                    if (--deviceState->pendingDevices == 0) {
                                      finishRefreshAccessPoints(deviceState->aps, onComplete);
                                    }
                                  }
                                }
                              }
                            }
                        );
                  });
            } catch (const sdbus::Error&) {
              if (--deviceState->pendingDevices == 0) {
                finishRefreshAccessPoints(deviceState->aps, onComplete);
              }
            }
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("refreshAccessPoints: {}", e.what());
    onComplete();
  }
}

void NmWifiScanner::finishRefreshAccessPoints(
    std::vector<AccessPointInfo>& aps, const std::function<void()>& onComplete
) {
  // Deduplicate by SSID, keeping the strongest (and marking active if any entry is active).
  std::vector<AccessPointInfo> deduped;
  deduped.reserve(aps.size());
  for (auto& ap : aps) {
    auto it = std::ranges::find(deduped, ap.ssid, &AccessPointInfo::ssid);
    if (it == deduped.end()) {
      deduped.push_back(std::move(ap));
      continue;
    }
    if (ap.active) {
      if (!it->active || ap.strength > it->strength) {
        *it = std::move(ap);
      } else {
        it->active = true;
      }
      continue;
    }
    if (it->active) {
      continue;
    }
    if (ap.strength > it->strength) {
      it->strength = ap.strength;
      it->path = ap.path;
      it->devicePath = ap.devicePath;
      it->secured = ap.secured;
      it->keyManagement = ap.keyManagement;
    }
  }
  std::ranges::sort(deduped, [](const AccessPointInfo& a, const AccessPointInfo& b) {
    if (a.active != b.active) {
      return a.active;
    }
    return a.strength > b.strength;
  });

  m_accessPoints = std::move(deduped);
  onComplete();
}

void NmWifiScanner::beginScan(std::int64_t lastScanBaseline) {
  m_scanning = true;
  m_scanBaselineLastScan = lastScanBaseline;
  m_scanTimeoutTimer.start(kScanTimeout, [this] {
    if (!m_scanning) {
      return;
    }
    kLog.debug("scan timed out after {}s without a LastScan update", kScanTimeout.count());
    endScan();
    m_onScanTimeout();
  });
}

void NmWifiScanner::endScan() {
  if (!m_scanning) {
    return;
  }
  m_scanning = false;
  m_scanTimeoutTimer.stop();
}
