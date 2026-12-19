#include "dbus/network/nm_active_connections.h"

#include "core/log.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/system_bus.h"

#include <algorithm>
#include <sdbus-c++/IProxy.h>

using namespace nm_dbus;

namespace {

  constexpr Logger kLog("network");

  struct VpnRefreshState {
    std::vector<VpnConnectionInfo> vpns;
    std::set<std::string> vpnPaths;
    int pending = 0;
  };

  struct ActiveConnectionScan {
    std::set<std::string> activeProfilePaths;    // profiles activating or activated
    std::set<std::string> activatedProfilePaths; // profiles fully activated only
    std::set<std::string> vpnActivePaths;        // active-connection object paths belonging to VPN profiles
    bool anyCellularActive = false;              // a gsm active connection is activating or activated
    int pending = 0;
  };

} // namespace

NmActiveConnections::NmActiveConnections(
    SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, std::function<void()> onActiveStateChanged
)
    : m_bus(bus), m_nm(nm), m_onActiveStateChanged(std::move(onActiveStateChanged)) {}

void NmActiveConnections::clear() {
  m_lifetimeToken = std::make_shared<int>(0);
  m_vpnActiveWatchers.clear();
  m_vpnConnections.clear();
  m_anyVpnConnected = false;
  m_anyCellularActive = false;
}

void NmActiveConnections::refresh(const std::function<void()>& onComplete) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    auto settings =
        std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, kNmSettingsObjectPath));
    settings->callMethodAsync("ListConnections")
        .onInterface(kNmSettingsInterface)
        .uponReplyInvoke([this, lifetimeToken, settings, onComplete](
                             std::optional<sdbus::Error> err, const std::vector<sdbus::ObjectPath>& connectionPaths
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.debug("refreshVpnAndActiveConnections ListConnections failed: {}", err->what());
            onComplete();
            return;
          }

          if (connectionPaths.empty()) {
            m_vpnConnections.clear();
            m_anyVpnConnected = false;
            m_anyCellularActive = false;
            reconcileVpnActiveWatchers({});
            onComplete();
            return;
          }

          auto vpnState = std::make_shared<VpnRefreshState>();
          vpnState->pending = static_cast<int>(connectionPaths.size());

          auto finalize = [this, lifetimeToken, vpnState, onComplete] {
            if (lifetimeToken.expired()) {
              return;
            }
            std::ranges::sort(vpnState->vpns, [](const VpnConnectionInfo& a, const VpnConnectionInfo& b) {
              if (a.active != b.active) {
                return a.active;
              }
              return a.name < b.name;
            });
            m_vpnConnections = std::move(vpnState->vpns);
            onComplete();
          };

          auto markActiveAndFinalize = [this, lifetimeToken, vpnState, finalize] {
            if (lifetimeToken.expired()) {
              return;
            }
            m_nm->callMethodAsync("Get")
                .onInterface(kPropertiesInterface)
                .withArguments(kNmInterface, "ActiveConnections")
                .uponReplyInvoke([this, lifetimeToken, vpnState, finalize](
                                     std::optional<sdbus::Error> activeListErr, const sdbus::Variant& activeListValue
                                 ) {
                  if (lifetimeToken.expired()) {
                    return;
                  }
                  if (activeListErr.has_value()) {
                    kLog.debug("refreshVpnAndActiveConnections active list failed: {}", activeListErr->what());
                    m_anyVpnConnected = false;
                    m_anyCellularActive = false;
                    reconcileVpnActiveWatchers({});
                    finalize();
                    return;
                  }

                  std::vector<sdbus::ObjectPath> activePaths;
                  try {
                    activePaths = activeListValue.get<std::vector<sdbus::ObjectPath>>();
                  } catch (const sdbus::Error&) {
                    m_anyVpnConnected = false;
                    m_anyCellularActive = false;
                    reconcileVpnActiveWatchers({});
                    finalize();
                    return;
                  }

                  if (activePaths.empty()) {
                    m_anyVpnConnected = false;
                    m_anyCellularActive = false;
                    reconcileVpnActiveWatchers({});
                    finalize();
                    return;
                  }

                  auto activeState = std::make_shared<ActiveConnectionScan>();
                  activeState->pending = static_cast<int>(activePaths.size());

                  auto onActiveComplete = [this, lifetimeToken, vpnState, activeState, finalize] {
                    if (lifetimeToken.expired()) {
                      return;
                    }
                    if (--activeState->pending == 0) {
                      bool anyConnected = false;
                      for (auto& vpn : vpnState->vpns) {
                        if (activeState->activeProfilePaths.contains(vpn.path)) {
                          vpn.active = true;
                        }
                        if (activeState->activatedProfilePaths.contains(vpn.path)) {
                          anyConnected = true;
                        }
                      }
                      m_anyVpnConnected = anyConnected;
                      m_anyCellularActive = activeState->anyCellularActive;
                      reconcileVpnActiveWatchers(activeState->vpnActivePaths);
                      finalize();
                    }
                  };

                  for (const auto& activePath : activePaths) {
                    try {
                      auto active = std::shared_ptr<sdbus::IProxy>(
                          sdbus::createProxy(m_bus.connection(), kNmBusName, activePath)
                      );
                      const std::string activePathStr{activePath};
                      active->callMethodAsync("GetAll")
                          .onInterface(kPropertiesInterface)
                          .withArguments(kNmActiveConnectionInterface)
                          .uponReplyInvoke(
                              [lifetimeToken, active, vpnState, activeState, activePathStr,
                               onActiveComplete](
                                  std::optional<sdbus::Error> getAllErr, // NOLINT(performance-unnecessary-value-param)

                                  std::map<std::string, sdbus::Variant> properties
                              ) {
                                if (lifetimeToken.expired()) {
                                  return;
                                }
                                if (!getAllErr.has_value()) {
                                  std::uint32_t state = 0U;
                                  if (auto stateIt = properties.find("State"); stateIt != properties.end()) {
                                    try {
                                      state = stateIt->second.get<std::uint32_t>();
                                    } catch (const sdbus::Error&) {
                                      state = 0U;
                                    }
                                  }

                                  std::string type;
                                  if (auto typeIt = properties.find("Type"); typeIt != properties.end()) {
                                    try {
                                      type = typeIt->second.get<std::string>();
                                    } catch (const sdbus::Error&) {
                                    }
                                  }

                                  std::string profilePath;
                                  if (auto connIt = properties.find("Connection"); connIt != properties.end()) {
                                    try {
                                      profilePath = connIt->second.get<sdbus::ObjectPath>();
                                    } catch (const sdbus::Error&) {
                                    }
                                  }

                                  const bool activatingOrActivated = state == kNmActiveConnectionStateActivating
                                      || state == kNmActiveConnectionStateActivated;
                                  if (type == kNmCellularConnectionType && activatingOrActivated) {
                                    activeState->anyCellularActive = true;
                                  }

                                  if (!profilePath.empty()) {
                                    if (vpnState->vpnPaths.contains(profilePath)) {
                                      activeState->vpnActivePaths.insert(activePathStr);
                                    }
                                    if (activatingOrActivated) {
                                      activeState->activeProfilePaths.insert(profilePath);
                                      if (state == kNmActiveConnectionStateActivated) {
                                        activeState->activatedProfilePaths.insert(profilePath);
                                      }
                                    }
                                  }
                                }
                                onActiveComplete();
                              }
                          );
                    } catch (const sdbus::Error&) {
                      onActiveComplete();
                    }
                  }
                });
          };

          for (const auto& connectionPath : connectionPaths) {
            try {
              auto connection =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, connectionPath));
              connection->callMethodAsync("GetSettings")
                  .onInterface(kNmSettingsConnectionInterface)
                  .uponReplyInvoke(
                      [lifetimeToken, connection, vpnState, connectionPath, markActiveAndFinalize,
                       onComplete](
                          std::optional<sdbus::Error> getErr, // NOLINT(performance-unnecessary-value-param)

                          std::map<std::string, std::map<std::string, sdbus::Variant>> cfg
                      ) {
                        if (lifetimeToken.expired()) {
                          return;
                        }
                        if (!getErr.has_value()) {
                          auto connIt = cfg.find("connection");
                          if (connIt != cfg.end()) {
                            auto typeIt = connIt->second.find("type");
                            if (typeIt != connIt->second.end()) {
                              try {
                                const auto type = typeIt->second.get<std::string>();
                                const bool hasVpnSection = cfg.contains("vpn");
                                const bool vpnLikeType = type == "vpn" || type == "wireguard";
                                if (vpnLikeType || hasVpnSection) {
                                  VpnConnectionInfo info;
                                  info.path = std::string(connectionPath);
                                  auto idIt = connIt->second.find("id");
                                  if (idIt != connIt->second.end()) {
                                    try {
                                      info.name = idIt->second.get<std::string>();
                                    } catch (const sdbus::Error&) {
                                    }
                                  }
                                  if (info.name.empty()) {
                                    info.name = info.path;
                                  }
                                  info.active = false;
                                  vpnState->vpnPaths.insert(info.path);
                                  vpnState->vpns.push_back(std::move(info));
                                }
                              } catch (const sdbus::Error&) {
                              }
                            }
                          }
                        }
                        if (--vpnState->pending == 0) {
                          markActiveAndFinalize();
                        }
                      }
                  );
            } catch (const sdbus::Error&) {
              if (--vpnState->pending == 0) {
                markActiveAndFinalize();
              }
            }
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("refreshVpnAndActiveConnections: {}", e.what());
    onComplete();
  }
}

void NmActiveConnections::reconcileVpnActiveWatchers(const std::set<std::string>& activePaths) {
  // VPN state transitions (Activating -> Activated, teardown) don't always move
  // PrimaryConnection, so watch each VPN active connection directly and refresh
  // when its state changes. Called from async reply context only — never from a
  // watcher's own signal handler — so erasing watchers here is safe.
  std::erase_if(m_vpnActiveWatchers, [&activePaths](const auto& entry) { return !activePaths.contains(entry.first); });
  for (const auto& activePath : activePaths) {
    if (m_vpnActiveWatchers.contains(activePath)) {
      continue;
    }
    try {
      auto proxy = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{activePath});
      proxy->uponSignal("PropertiesChanged")
          .onInterface(kPropertiesInterface)
          .call([this](
                    const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                    const std::vector<std::string>& /*invalidatedProperties*/
                ) {
            const bool activeStateChanged =
                interfaceName == kNmActiveConnectionInterface && changedProperties.contains("State");
            const bool vpnStateChanged =
                interfaceName == kNmVpnConnectionInterface && changedProperties.contains("VpnState");
            if (activeStateChanged || vpnStateChanged) {
              m_onActiveStateChanged();
            }
          });
      m_vpnActiveWatchers.emplace(activePath, std::move(proxy));
    } catch (const sdbus::Error& e) {
      kLog.debug("vpn active watcher failed {}: {}", activePath, e.what());
    }
  }
}
