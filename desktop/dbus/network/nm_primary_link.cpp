#include "dbus/network/nm_primary_link.h"

#include "core/log.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/network/nm_portal.h"
#include "dbus/system_bus.h"

#include <array>
#include <cstdio>
#include <sdbus-c++/IProxy.h>

using namespace nm_dbus;

namespace {

  constexpr Logger kLog("network");

  std::string ipv4FromUint(std::uint32_t addrLe) {
    // NM stores IPv4 addresses as native-byte-order uint32 in network order bytes.
    // I.e. the bytes a.b.c.d are laid out in memory low->high as a,b,c,d.
    std::array<std::uint8_t, 4> bytes{};
    bytes[0] = static_cast<std::uint8_t>(addrLe & 0xffU);
    bytes[1] = static_cast<std::uint8_t>((addrLe >> 8) & 0xffU);
    bytes[2] = static_cast<std::uint8_t>((addrLe >> 16) & 0xffU);
    bytes[3] = static_cast<std::uint8_t>((addrLe >> 24) & 0xffU);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", bytes[0], bytes[1], bytes[2], bytes[3]);
    return std::string(buf);
  }

  // Best physical (ethernet/wifi) device with an active connection found so far.
  struct PhysicalPrimaryScan {
    std::string connectionPath;
    std::string devicePath;
    int score = 0;
    int pending = 0;
    std::function<void(std::string, std::string)> done;
  };

} // namespace

NmPrimaryLink::NmPrimaryLink(SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onChanged)
    : m_bus(bus), m_nm(nm), m_onChanged(std::move(onChanged)) {}

void NmPrimaryLink::clear() {
  m_lifetimeToken = std::make_shared<int>(0);
  m_activeConnection.reset();
  m_activeDevice.reset();
  m_activeAp.reset();
  m_activeConnectionPath.clear();
  m_activeDevicePath.clear();
  m_activeApPath.clear();
  m_rebindInFlight = false;
  m_rebindQueued = false;
}

void NmPrimaryLink::requestRebind() {
  if (m_nm == nullptr) {
    return;
  }
  if (m_rebindInFlight) {
    m_rebindQueued = true;
    return;
  }
  m_rebindInFlight = true;
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("Get")
        .onInterface(kPropertiesInterface)
        .withArguments(kNmInterface, "PrimaryConnection")
        .uponReplyInvoke([this, lifetimeToken](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             const sdbus::Variant& value
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          std::string primaryPath;
          if (!err.has_value()) {
            try {
              primaryPath = value.get<sdbus::ObjectPath>();
            } catch (const sdbus::Error&) {
            }
          }
          // PrimaryConnection stays "/" until a connection finishes activating,
          // and it points at the VPN when one holds the default route. In both
          // cases resolve the physical ethernet/wifi link instead, so the state
          // (and disconnect target) always describe the physical connection.
          if (primaryPath.empty() || primaryPath == "/") {
            resolvePhysicalPrimary(false, [this](const std::string& connectionPath, const std::string& devicePath) {
              adoptActiveConnection(connectionPath, devicePath);
            });
            return;
          }
          try {
            auto primary = std::shared_ptr<sdbus::IProxy>(
                sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{primaryPath})
            );
            primary->callMethodAsync("GetAll")
                .onInterface(kPropertiesInterface)
                .withArguments(kNmActiveConnectionInterface)
                .uponReplyInvoke(
                    [this, lifetimeToken, primary, primaryPath](
                        std::optional<sdbus::Error> getAllErr, // NOLINT(performance-unnecessary-value-param)

                        std::map<std::string, sdbus::Variant> properties
                    ) {
                      if (lifetimeToken.expired()) {
                        return;
                      }
                      std::string type;
                      std::string devicePath;
                      if (!getAllErr.has_value()) {
                        if (auto typeIt = properties.find("Type"); typeIt != properties.end()) {
                          try {
                            type = typeIt->second.get<std::string>();
                          } catch (const sdbus::Error&) {
                          }
                        }
                        if (auto devIt = properties.find("Devices"); devIt != properties.end()) {
                          try {
                            const auto devices = devIt->second.get<std::vector<sdbus::ObjectPath>>();
                            if (!devices.empty()) {
                              devicePath = devices.front();
                            }
                          } catch (const sdbus::Error&) {
                          }
                        }
                      }
                      if (type == kNmVpnConnectionType || type == kNmWireguardConnectionType) {
                        // A VPN holding the default route must not masquerade as the
                        // physical link; describe the ethernet/wifi device beneath it.
                        resolvePhysicalPrimary(
                            true, [this](const std::string& connectionPath, const std::string& physicalDevicePath) {
                              adoptActiveConnection(connectionPath, physicalDevicePath);
                            }
                        );
                      } else {
                        // Any real default-route link (wired, wireless, bridge, bond, …)
                        // is itself the connection to describe.
                        adoptActiveConnection(primaryPath, devicePath);
                      }
                    }
                );
          } catch (const sdbus::Error&) {
            resolvePhysicalPrimary(true, [this](const std::string& connectionPath, const std::string& devicePath) {
              adoptActiveConnection(connectionPath, devicePath);
            });
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("requestRebind dispatch failed: {}", e.what());
    m_rebindInFlight = false;
    m_onChanged();
  }
}

void NmPrimaryLink::resolvePhysicalPrimary(
    bool allowActivatedAsPrimary, const std::function<void(std::string connectionPath, std::string devicePath)>& done
) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("GetDevices")
        .onInterface(kNmInterface)
        .uponReplyInvoke([this, lifetimeToken, allowActivatedAsPrimary,
                          done](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             const std::vector<sdbus::ObjectPath>& devices
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value() || devices.empty()) {
            done({}, {});
            return;
          }

          auto scan = std::make_shared<PhysicalPrimaryScan>();
          scan->pending = static_cast<int>(devices.size());
          scan->done = done;

          for (const auto& devicePath : devices) {
            try {
              auto device =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, devicePath));
              const std::string& devicePathStr{devicePath};
              device->callMethodAsync("GetAll")
                  .onInterface(kPropertiesInterface)
                  .withArguments(kNmDeviceInterface)
                  .uponReplyInvoke(
                      [lifetimeToken, device, scan, devicePathStr, allowActivatedAsPrimary](
                          std::optional<sdbus::Error> devErr, // NOLINT(performance-unnecessary-value-param)

                          std::map<std::string, sdbus::Variant> properties
                      ) {
                        if (lifetimeToken.expired()) {
                          return;
                        }
                        if (!devErr.has_value()) {
                          std::uint32_t deviceType = 0U;
                          std::uint32_t state = 0U;
                          std::string activePath;
                          if (auto it = properties.find("DeviceType"); it != properties.end()) {
                            try {
                              deviceType = it->second.get<std::uint32_t>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                          if (auto it = properties.find("State"); it != properties.end()) {
                            try {
                              state = it->second.get<std::uint32_t>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                          if (auto it = properties.find("ActiveConnection"); it != properties.end()) {
                            try {
                              activePath = it->second.get<sdbus::ObjectPath>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                          const bool physical = deviceType == kNmDeviceTypeEthernet
                              || deviceType == kNmDeviceTypeWifi
                              || deviceType == kNmDeviceTypeModem;
                          if (physical && !activePath.empty() && activePath != "/") {
                            // Activation tier dominates the device rank, so an activated
                            // link always outranks an activating one no matter the medium.
                            // An activated device only counts as the connected primary
                            // once NM has an established default route; otherwise it may
                            // be a bridge/bond slave that activates long before the link
                            // it feeds is usable.
                            int tier = 0;
                            if (allowActivatedAsPrimary && state == kNmDeviceStateActivated) {
                              tier = 2;
                            } else if (state >= kNmDeviceStatePrepare && state < kNmDeviceStateActivated) {
                              tier = 1;
                            }
                            // Ethernet over wifi over cellular.
                            int deviceRank = 0;
                            if (deviceType == kNmDeviceTypeEthernet) {
                              deviceRank = 2;
                            } else if (deviceType == kNmDeviceTypeWifi) {
                              deviceRank = 1;
                            }
                            const int score = tier > 0 ? (tier * 10) + deviceRank : 0;
                            if (score > scan->score) {
                              scan->score = score;
                              scan->connectionPath = activePath;
                              scan->devicePath = devicePathStr;
                            }
                          }
                        }
                        if (--scan->pending == 0 && scan->done) {
                          scan->done(scan->connectionPath, scan->devicePath);
                        }
                      }
                  );
            } catch (const sdbus::Error&) {
              if (--scan->pending == 0 && scan->done) {
                scan->done(scan->connectionPath, scan->devicePath);
              }
            }
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("resolvePhysicalPrimary dispatch failed: {}", e.what());
    done({}, {});
  }
}

void NmPrimaryLink::adoptActiveConnection(const std::string& connectionPath, const std::string& devicePath) {
  const bool valid = !connectionPath.empty() && connectionPath != "/";
  const std::string normalized = valid ? connectionPath : std::string{};
  if (normalized != m_activeConnectionPath) {
    m_activeConnectionPath = normalized;
    // Safe: adoptActiveConnection only runs in async reply context, never
    // inside this proxy's own signal handler.
    m_activeConnection.reset();
    if (valid) {
      try {
        m_activeConnection = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{normalized});
        m_activeConnection->uponSignal("PropertiesChanged")
            .onInterface(kPropertiesInterface)
            .call([this](
                      const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                      const std::vector<std::string>& /*invalidatedProperties*/
                  ) {
              if (interfaceName != kNmActiveConnectionInterface) {
                return;
              }
              if (changedProperties.contains("Devices")
                  || changedProperties.contains("State")
                  || changedProperties.contains("Ip4Config")) {
                requestRebind();
              }
            });
      } catch (const sdbus::Error& e) {
        kLog.debug("active connection proxy failed: {}", e.what());
        m_activeConnection.reset();
      }
    }
  }
  rebindActiveDevice(devicePath);

  m_rebindInFlight = false;
  m_onChanged();
  if (m_rebindQueued) {
    m_rebindQueued = false;
    requestRebind();
  }
}

void NmPrimaryLink::rebindActiveDevice(const std::string& devicePath) {
  const std::string normalized = (devicePath.empty() || devicePath == "/") ? std::string{} : devicePath;
  if (normalized == m_activeDevicePath && (normalized.empty() || m_activeDevice != nullptr)) {
    return;
  }
  m_activeDevicePath = normalized;
  m_activeDevice.reset();
  rebindActiveAccessPoint({});

  if (normalized.empty()) {
    return;
  }

  try {
    m_activeDevice = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{normalized});
    m_activeDevice->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this](
                  const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                  const std::vector<std::string>& /*invalidatedProperties*/
              ) {
          if (interfaceName == kNmDeviceInterface) {
            if (changedProperties.contains("Ip4Config")
                || changedProperties.contains("State")
                || changedProperties.contains("Interface")) {
              m_onChanged();
            }
          } else if (interfaceName == kNmDeviceWirelessInterface && changedProperties.contains("ActiveAccessPoint")) {
            std::string apPath;
            try {
              apPath = changedProperties.at("ActiveAccessPoint").get<sdbus::ObjectPath>();
            } catch (const sdbus::Error&) {
            }
            rebindActiveAccessPoint(apPath);
            m_onChanged();
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("device proxy failed: {}", e.what());
    m_activeDevice.reset();
    return;
  }

  // Wireless probe: GetAll on the wireless interface succeeds only for wifi
  // devices and carries ActiveAccessPoint, so no DeviceType read is needed.
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    auto probe = std::shared_ptr<sdbus::IProxy>(
        sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{normalized})
    );
    probe->callMethodAsync("GetAll")
        .onInterface(kPropertiesInterface)
        .withArguments(kNmDeviceWirelessInterface)
        .uponReplyInvoke([this, lifetimeToken, probe, normalized](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             std::map<std::string, sdbus::Variant> properties
                         ) {
          if (lifetimeToken.expired() || err.has_value() || m_activeDevicePath != normalized) {
            return;
          }
          std::string apPath;
          if (auto it = properties.find("ActiveAccessPoint"); it != properties.end()) {
            try {
              apPath = it->second.get<sdbus::ObjectPath>();
            } catch (const sdbus::Error&) {
            }
          }
          rebindActiveAccessPoint(apPath);
          m_onChanged();
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("device wireless probe failed {}: {}", normalized, e.what());
  }
}

void NmPrimaryLink::rebindActiveAccessPoint(const std::string& apPath) {
  if (apPath == m_activeApPath && m_activeAp != nullptr) {
    return;
  }
  m_activeApPath = apPath;
  m_activeAp.reset();
  if (apPath.empty() || apPath == "/") {
    return;
  }
  try {
    m_activeAp = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{apPath});
    m_activeAp->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this](
                  const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                  const std::vector<std::string>& /*invalidatedProperties*/
              ) {
          if (interfaceName != kNmAccessPointInterface) {
            return;
          }
          if (changedProperties.contains("Strength") || changedProperties.contains("Ssid")) {
            m_onChanged();
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("AP proxy failed: {}", e.what());
    m_activeAp.reset();
  }
}
void NmPrimaryLink::readState(
    NetworkState seed, bool vpnFromList, const std::function<void(NetworkState)>& onComplete
) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  auto next = std::make_shared<NetworkState>(std::move(seed));
  const std::string activeConnectionPath = m_activeConnectionPath;
  const std::string activeDevicePath = m_activeDevicePath;
  const std::string activeApPath = m_activeApPath;

  auto finish = [lifetimeToken, next, vpnFromList, onComplete] {
    if (lifetimeToken.expired()) {
      return;
    }
    // vpnActive is informational only — an active VPN must not masquerade as
    // physical connectivity (connected/kind describe the physical link).
    if (!next->vpnActive && vpnFromList) {
      next->vpnActive = true;
    }
    onComplete(std::move(*next));
  };

  auto readActiveAccessPoint = [this, lifetimeToken, next, finish, activeApPath] {
    if (activeApPath.empty() || activeApPath == "/") {
      finish();
      return;
    }

    try {
      auto apProxy = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{activeApPath})
      );
      apProxy->callMethodAsync("GetAll")
          .onInterface(kPropertiesInterface)
          .withArguments(kNmAccessPointInterface)
          .uponReplyInvoke([lifetimeToken, next, finish,
                            apProxy](
                               std::optional<sdbus::Error> apErr, // NOLINT(performance-unnecessary-value-param)
                               std::map<std::string, sdbus::Variant> apProperties
                           ) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (!apErr.has_value()) {
              if (auto ssidIt = apProperties.find("Ssid"); ssidIt != apProperties.end()) {
                try {
                  const auto ssidBytes = ssidIt->second.get<std::vector<std::uint8_t>>();
                  next->ssid.assign(ssidBytes.begin(), ssidBytes.end());
                } catch (const sdbus::Error&) {
                }
              }
              if (auto strengthIt = apProperties.find("Strength"); strengthIt != apProperties.end()) {
                try {
                  next->signalStrength = strengthIt->second.get<std::uint8_t>();
                } catch (const sdbus::Error&) {
                }
              }
              if (auto freqIt = apProperties.find("Frequency"); freqIt != apProperties.end()) {
                try {
                  next->frequencyMhz = freqIt->second.get<std::uint32_t>();
                } catch (const sdbus::Error&) {
                }
              }
            }
            finish();
          });
    } catch (const sdbus::Error&) {
      finish();
    }
  };

  auto readDeviceState = [this, lifetimeToken, next, finish, readActiveAccessPoint, activeDevicePath] {
    if (activeDevicePath.empty() || activeDevicePath == "/") {
      finish();
      return;
    }

    try {
      auto deviceProxy = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{activeDevicePath})
      );
      deviceProxy->callMethodAsync("GetAll")
          .onInterface(kPropertiesInterface)
          .withArguments(kNmDeviceInterface)
          .uponReplyInvoke([this, lifetimeToken, next, finish, readActiveAccessPoint, deviceProxy](
                               std::optional<sdbus::Error> deviceErr, // NOLINT(performance-unnecessary-value-param)

                               std::map<std::string, sdbus::Variant> deviceProperties
                           ) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (!deviceErr.has_value()) {
              std::uint32_t deviceType = 0U;
              if (auto typeIt = deviceProperties.find("DeviceType"); typeIt != deviceProperties.end()) {
                try {
                  deviceType = typeIt->second.get<std::uint32_t>();
                } catch (const sdbus::Error&) {
                }
              }

              if (auto ifaceIt = deviceProperties.find("Interface"); ifaceIt != deviceProperties.end()) {
                try {
                  next->interfaceName = ifaceIt->second.get<std::string>();
                } catch (const sdbus::Error&) {
                }
              }

              std::string ip4ConfigPath;
              if (auto ip4It = deviceProperties.find("Ip4Config"); ip4It != deviceProperties.end()) {
                try {
                  ip4ConfigPath = ip4It->second.get<sdbus::ObjectPath>();
                } catch (const sdbus::Error&) {
                }
              }

              if (deviceType == kNmDeviceTypeWifi) {
                next->kind = NetworkConnectivity::Wireless;
              } else if (deviceType == kNmDeviceTypeModem) {
                next->kind = NetworkConnectivity::Cellular;
              } else if (
                  deviceType == kNmDeviceTypeEthernet
                  || deviceType == kNmDeviceTypeBridge
                  || deviceType == kNmDeviceTypeBond
                  || deviceType == kNmDeviceTypeTeam
                  || deviceType == kNmDeviceTypeVlan
              ) {
                next->kind = NetworkConnectivity::Wired;
              }
              // Remaining device types (wireguard, tun, …) are VPN/overlay virtual
              // links and must not be reported as wired; kind stays Unknown.

              auto finishAfterIp4 = [lifetimeToken, finish, readActiveAccessPoint, deviceType] {
                if (lifetimeToken.expired()) {
                  return;
                }
                if (deviceType == kNmDeviceTypeWifi) {
                  readActiveAccessPoint();
                } else {
                  finish();
                }
              };

              if (ip4ConfigPath.empty() || ip4ConfigPath == "/") {
                finishAfterIp4();
                return;
              }

              try {
                auto ip4Proxy = std::shared_ptr<sdbus::IProxy>(
                    sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{ip4ConfigPath})
                );
                ip4Proxy->callMethodAsync("GetAll")
                    .onInterface(kPropertiesInterface)
                    .withArguments(k_nmIp4ConfigInterface)
                    .uponReplyInvoke(
                        [lifetimeToken, next, finishAfterIp4, ip4Proxy](
                            std::optional<sdbus::Error> ip4Err, // NOLINT(performance-unnecessary-value-param)

                            std::map<std::string, sdbus::Variant> ip4Properties
                        ) {
                          if (lifetimeToken.expired()) {
                            return;
                          }
                          if (!ip4Err.has_value()) {
                            if (auto addressDataIt = ip4Properties.find("AddressData");
                                addressDataIt != ip4Properties.end()) {
                              try {
                                const auto addressData =
                                    addressDataIt->second.get<std::vector<std::map<std::string, sdbus::Variant>>>();
                                for (const auto& entry : addressData) {
                                  auto addressIt = entry.find("address");
                                  if (addressIt == entry.end()) {
                                    continue;
                                  }
                                  try {
                                    next->ipv4 = addressIt->second.get<std::string>();
                                  } catch (const sdbus::Error&) {
                                  }
                                  if (!next->ipv4.empty()) {
                                    break;
                                  }
                                }
                              } catch (const sdbus::Error&) {
                              }
                            }

                            if (next->ipv4.empty()) {
                              if (auto addressesIt = ip4Properties.find("Addresses");
                                  addressesIt != ip4Properties.end()) {
                                try {
                                  const auto addresses =
                                      addressesIt->second.get<std::vector<std::vector<std::uint32_t>>>();
                                  if (!addresses.empty() && !addresses.front().empty()) {
                                    next->ipv4 = ipv4FromUint(addresses.front().front());
                                  }
                                } catch (const sdbus::Error&) {
                                }
                              }
                            }
                          }
                          finishAfterIp4();
                        }
                    );
                return;
              } catch (const sdbus::Error&) {
              }

              finishAfterIp4();
              return;
            }

            finish();
          });
    } catch (const sdbus::Error&) {
      finish();
    }
  };

  auto readActiveConnectionState = [this, lifetimeToken, next, finish, readDeviceState, activeConnectionPath] {
    if (activeConnectionPath.empty() || activeConnectionPath == "/") {
      readDeviceState();
      return;
    }

    try {
      auto connectionProxy = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{activeConnectionPath})
      );
      connectionProxy->callMethodAsync("GetAll")
          .onInterface(kPropertiesInterface)
          .withArguments(kNmActiveConnectionInterface)
          .uponReplyInvoke([lifetimeToken, next, readDeviceState, connectionProxy](
                               std::optional<sdbus::Error> connErr, // NOLINT(performance-unnecessary-value-param)

                               std::map<std::string, sdbus::Variant> connectionProperties
                           ) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (!connErr.has_value()) {
              std::string type;
              if (auto typeIt = connectionProperties.find("Type"); typeIt != connectionProperties.end()) {
                try {
                  type = typeIt->second.get<std::string>();
                } catch (const sdbus::Error&) {
                }
              }

              std::uint32_t state = 0U;
              if (auto stateIt = connectionProperties.find("State"); stateIt != connectionProperties.end()) {
                try {
                  state = stateIt->second.get<std::uint32_t>();
                } catch (const sdbus::Error&) {
                }
              }

              next->vpnActive = (type == "vpn" || type == "wireguard");
              next->connected = state == kNmActiveConnectionStateActivated;
              next->resolving = state == kNmActiveConnectionStateActivating;
            }

            readDeviceState();
          });
    } catch (const sdbus::Error&) {
      readDeviceState();
    }
  };

  try {
    m_nm->callMethodAsync("GetAll")
        .onInterface(kPropertiesInterface)
        .withArguments(kNmInterface)
        .uponReplyInvoke([lifetimeToken, next, readActiveConnectionState](
                             std::optional<sdbus::Error> nmErr, // NOLINT(performance-unnecessary-value-param)

                             std::map<std::string, sdbus::Variant> nmProperties
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (!nmErr.has_value()) {
            next->portal = nm_portal::read(nmProperties);
            if (auto wirelessEnabledIt = nmProperties.find("WirelessEnabled");
                wirelessEnabledIt != nmProperties.end()) {
              try {
                next->wirelessEnabled = wirelessEnabledIt->second.get<bool>();
              } catch (const sdbus::Error&) {
              }
            }
          }
          readActiveConnectionState();
        });
  } catch (const sdbus::Error&) {
    readActiveConnectionState();
  }
}
