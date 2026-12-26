#include "dbus/network/network_manager_service.h"

#include "core/log.h"
#include "dbus/authorization.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/system_bus.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "system/rfkill_helper.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <optional>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("network");

  using namespace nm_dbus;

  // Tracks in-flight async refresh operations so we only emit state changes after all complete.
  struct PendingRefresh {
    std::vector<AccessPointInfo> capturedAps;
    std::vector<VpnConnectionInfo> capturedVpns;
    NmSavedConnections::Snapshot capturedSaved;
    int pendingOps = 0;
  };

  struct DeactivateLookup {
    bool dispatched = false;
    int pending = 0;
  };

} // namespace

NetworkManagerService::NetworkManagerService(SystemBus& bus)
    : m_bus(bus), m_primary(bus, m_nm, [this] { refresh(); }), m_saved(bus),
      m_activeConnections(bus, m_nm, [this] { refresh(); }), m_wifi(
                                                                 bus, m_nm, [this] { refresh(); },
                                                                 [this] {
                                                                   m_emitOnNextRefresh = true;
                                                                   refresh();
                                                                 }
                                                             ),
      m_apActivator(
          bus, m_nm, m_saved, [this] { refresh(); },
          [this] {
            m_emitOnNextRefresh = true;
            refresh();
          }
      ) {
  m_lifetimeToken = std::make_shared<int>(0);
  // NetworkManager can start after the shell or restart mid-session. Follow its bus name instead of
  // fixing availability at construction, or a shell started while it is down never shows a network.
  m_busDaemon = sdbus::createProxy(m_bus.connection(), kDbusBusName, kDbusObjectPath);
  m_busDaemon->uponSignal("NameOwnerChanged")
      .onInterface(kDbusInterface)
      .call([this](const std::string& name, const std::string& oldOwner, const std::string& newOwner) {
        if (name != kNmBusName) {
          return;
        }
        if (newOwner.empty()) {
          kLog.info("NetworkManager left the bus");
          detach();
          return;
        }
        // Already attached to this owner when the constructor saw it before the signal arrived.
        if (oldOwner.empty() && available()) {
          return;
        }
        kLog.info("NetworkManager appeared on the bus");
        detach();
        try {
          attach();
        } catch (const sdbus::Error& e) {
          kLog.warn("NetworkManager attach failed: {}", e.what());
          detach();
        }
      });

  if (bus.nameHasOwner(kNmBusName)) {
    attach();
  } else {
    kLog.info("NetworkManager not on the bus; waiting for it to appear");
  }
}

void NetworkManagerService::attach() {
  m_nm = sdbus::createProxy(m_bus.connection(), kNmBusName, kNmObjectPath);
  m_nm->uponSignal("PropertiesChanged")
      .onInterface(kPropertiesInterface)
      .call([this](
                const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                const std::vector<std::string>& /*invalidatedProperties*/
            ) {
        if (interfaceName != kNmInterface) {
          return;
        }
        std::optional<bool> wirelessEnabled;
        if (auto it = changedProperties.find("WirelessEnabled"); it != changedProperties.end()) {
          try {
            wirelessEnabled = it->second.get<bool>();
          } catch (const sdbus::Error&) {
          }
        }
        if (wirelessEnabled == false) {
          m_wifi.wirelessEnabledChanged(false);
        }
        if (changedProperties.contains("PrimaryConnection")
            || changedProperties.contains("ActiveConnections")
            || changedProperties.contains("WirelessEnabled")
            || changedProperties.contains("State")
            || changedProperties.contains("Connectivity")
            || changedProperties.contains("ConnectivityCheckEnabled")
            || changedProperties.contains("ConnectivityCheckUri")) {
          m_primary.requestRebind();
        }
        if (wirelessEnabled == true) {
          m_wifi.wirelessEnabledChanged(true);
        }
      });

  // Profile edits by another client need not change the active link or trigger a Wi-Fi scan.
  m_profileSignals = m_bus.connection().addMatch(
      "type='signal',sender='"
          + std::string(kNmBusName)
          + "',path_namespace='"
          + std::string(kNmSettingsObjectPath)
          + "'",
      [this](const sdbus::Message& signal) {
        const std::string_view member = signal.getMemberName();
        if (member == "Updated" || member == "NewConnection" || member == "ConnectionRemoved") {
          refresh();
        }
      },
      sdbus::return_slot
  );
  m_primary.requestRebind();
  requestScan();
}

void NetworkManagerService::detach() {
  if (m_nm == nullptr) {
    return;
  }
  // A new NetworkManager instance numbers its objects afresh, and replies still in flight from the old
  // one must not land in the new state: expire them together with every proxy and cached path.
  m_lifetimeToken = std::make_shared<int>(0);
  m_profileSignals.reset();
  m_nm.reset();
  m_primary.clear();
  m_wifi.clear();
  m_activeConnections.clear();
  m_apActivator.clear();
  m_saved.clear();
  m_profileOperation.clear();
  m_profileResult.clear();
  m_checking = false;
  updatePortalNotice({});
  m_refreshInFlight = false;
  m_refreshQueued = false;
  m_emitOnNextRefresh = false;
  m_pendingLocalWirelessEnabled.reset();

  const bool hadSnapshot = m_hasStateSnapshot;
  m_state = {};
  m_hasStateSnapshot = false;
  const auto completions = std::exchange(m_pendingWirelessCompletions, {});
  for (const auto& completion : completions) {
    if (auto onComplete = std::move(*completion)) {
      onComplete(false);
    }
  }
  if (hadSnapshot && m_changeCallback) {
    m_changeCallback(m_state, NetworkChangeOrigin::External);
  }
}

NetworkManagerService::~NetworkManagerService() { m_lifetimeToken.reset(); }

void NetworkManagerService::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

void NetworkManagerService::refresh() {
  if (!available()) {
    return;
  }
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  if (m_refreshInFlight) {
    m_refreshQueued = true;
    return;
  }
  m_refreshInFlight = true;

  auto pending = std::make_shared<PendingRefresh>();
  pending->capturedAps = m_wifi.accessPoints();
  pending->capturedVpns = m_activeConnections.vpnConnections();
  pending->capturedSaved = m_saved.snapshot();
  pending->pendingOps = 3;

  // Must stay local: `pending` must not own a callback that captures `pending`, or the refresh
  // state cannot be freed when the completion path is skipped (e.g. lifetime expiry).
  auto onAllComplete = [this, pending, lifetimeToken] {
    if (lifetimeToken.expired()) {
      return;
    }
    readStateAsync([this, pending, lifetimeToken](NetworkState next) {
      if (lifetimeToken.expired()) {
        return;
      }
      const bool apsChanged = pending->capturedAps != m_wifi.accessPoints();
      const bool vpnsChanged = pending->capturedVpns != m_activeConnections.vpnConnections();
      const bool savedChanged = pending->capturedSaved.wifi != m_saved.snapshot().wifi;
      const bool wiredChanged = pending->capturedSaved.wired != m_saved.snapshot().wired;
      const bool cellularChanged = pending->capturedSaved.cellular != m_saved.snapshot().cellular;
      if (!next.connected) {
        next.portal.reset();
      }
      updatePortalNotice(next);
      const bool stateChanged = next != m_state;
      const bool firstSnapshot = !m_hasStateSnapshot;
      const bool wirelessEnabledChanged = next.wirelessEnabled != m_state.wirelessEnabled;
      const NetworkChangeOrigin origin = wirelessEnabledChanged
          ? consumeWirelessEnabledChangeOrigin(next.wirelessEnabled)
          : NetworkChangeOrigin::External;
      // User actions force an emit so the UI always observes their completion,
      // even when the resulting state is unchanged (e.g. a failed activation).
      const bool forceEmit = m_emitOnNextRefresh;
      m_emitOnNextRefresh = false;
      m_state = std::move(next);
      m_hasStateSnapshot = true;
      if ((firstSnapshot
           || stateChanged
           || apsChanged
           || vpnsChanged
           || savedChanged
           || wiredChanged
           || cellularChanged
           || forceEmit)
          && m_changeCallback) {
        m_changeCallback(m_state, origin);
      }
      // Async reply context: safe to drop retired activation proxies here.
      m_apActivator.releaseRetired();

      m_refreshInFlight = false;
      if (m_refreshQueued) {
        m_refreshQueued = false;
        refresh();
      }
    });
  };

  auto onOpComplete = [pending, lifetimeToken, onAllComplete] {
    if (lifetimeToken.expired()) {
      return;
    }
    if (--pending->pendingOps == 0) {
      onAllComplete();
    }
  };

  m_wifi.refresh(onOpComplete);
  m_activeConnections.refresh(onOpComplete);
  m_saved.refresh(onOpComplete);
}

void NetworkManagerService::requestScan() {
  if (available()) {
    m_wifi.requestScan();
  }
}

bool NetworkManagerService::activateAccessPoint(const AccessPointInfo& ap) {
  if (ap.devicePath.empty() || ap.path.empty()) {
    return false;
  }
  if (ap.active) {
    return true;
  }

  // Only try ActivateConnection("/") when we actually have a saved profile for
  // this SSID — NM matches by best fit, and a stray saved connection (e.g. for
  // another device, or a profile we thought was forgotten) would otherwise be
  // silently reused with whatever PSK it carries. When there is no saved
  // profile we create a temporary profile below. Secured new networks must use
  // the psk overload so the current connection is not torn down just to ask for
  // credentials.
  if (hasSavedConnection(ap.ssid) && m_apActivator.activateSaved(ap)) {
    return true;
  }

  if (ap.requiresCredentials()) {
    return false;
  }
  return available() && m_apActivator.addAndActivate(ap, std::nullopt);
}

bool NetworkManagerService::activateAccessPoint(const AccessPointInfo& ap, const std::string& psk) {
  if (ap.devicePath.empty() || ap.path.empty()) {
    return false;
  }
  if (ap.active) {
    return true;
  }
  if (ap.requiresCredentials() && psk.empty()) {
    return false;
  }
  // An 802.1X AP has no pre-shared key to accept. Falling through would build a
  // wpa-eap profile carrying a "psk", which NM rejects and which reads to the
  // user as a wrong password.
  if (ap.isEnterprise()) {
    kLog.warn("ssid={} needs 802.1X credentials, not a pre-shared key", ap.ssid);
    return false;
  }
  return available() && m_apActivator.addAndActivate(ap, psk);
}

bool NetworkManagerService::activateEnterpriseAccessPoint(
    const AccessPointInfo& ap, const network_enterprise::EnterpriseCredentials& credentials
) {
  if (ap.devicePath.empty() || ap.path.empty()) {
    return false;
  }
  if (ap.active) {
    return true;
  }
  if (!ap.isEnterprise()) {
    kLog.warn("enterprise activation requested for non-802.1X ssid={}", ap.ssid);
    return false;
  }
  if (!network_enterprise::passwordAuthUsable(ap.keyManagement)) {
    kLog.warn("ssid={} requires certificate-based EAP (WPA3-Enterprise 192-bit); not supported yet", ap.ssid);
    return false;
  }
  const auto problem = network_enterprise::validate(credentials);
  if (problem != network_enterprise::Validation::Ok) {
    kLog.warn("enterprise credentials rejected for ssid={} reason={}", ap.ssid, static_cast<std::uint32_t>(problem));
    return false;
  }
  return available() && m_apActivator.addAndActivate(ap, std::nullopt, credentials);
}

bool NetworkManagerService::activateVpnConnection(const VpnConnectionInfo& vpn) {
  if (!available()) {
    return false;
  }
  if (vpn.path.empty()) {
    return false;
  }
  try {
    // Async: ActivateConnection can involve polkit/agent interactions, and a
    // synchronous call can stall the main loop while authorization is pending.
    const std::string vpnName = vpn.name;
    const std::string vpnPath = vpn.path;
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    pollen::dbus::interactiveCall(*m_nm, kNmInterface, "ActivateConnection")
        .withArguments(sdbus::ObjectPath{vpnPath}, sdbus::ObjectPath{"/"}, sdbus::ObjectPath{"/"})
        .uponReplyInvoke([this, lifetimeToken, vpnName,
                          vpnPath](std::optional<sdbus::Error> err, sdbus::ObjectPath activePath) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("ActivateConnection(vpn) failed name={} path={}: {}", vpnName, vpnPath, err->what());
          } else {
            kLog.info("activating vpn name={} active={}", vpnName, std::string(std::move(activePath)));
          }
          m_emitOnNextRefresh = true;
          refresh();
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("ActivateConnection(vpn) failed name={} path={} err={}", vpn.name, vpn.path, e.what());
    return false;
  }
}

bool NetworkManagerService::deactivateVpnConnection(const VpnConnectionInfo& vpn) {
  if (vpn.path.empty()) {
    return false;
  }
  return deactivateConnectionsByProfilePaths({vpn.path}, "vpn");
}

bool NetworkManagerService::deactivateCellularConnection() {
  if (m_saved.snapshot().cellular.empty()) {
    return false;
  }
  const std::set<std::string> profilePaths(m_saved.snapshot().cellular.begin(), m_saved.snapshot().cellular.end());
  return deactivateConnectionsByProfilePaths(profilePaths, "cellular");
}

bool NetworkManagerService::deactivateConnectionsByProfilePaths(
    const std::set<std::string>& profilePaths, std::string_view kindTag
) {
  if (!available()) {
    return false;
  }
  const std::string tag{kindTag};
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("Get")
        .onInterface(kPropertiesInterface)
        .withArguments(kNmInterface, "ActiveConnections")
        .uponReplyInvoke([this, lifetimeToken, profilePaths,
                          tag](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             const sdbus::Variant& activeListValue
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          std::vector<sdbus::ObjectPath> activePaths;
          if (!err.has_value()) {
            try {
              activePaths = activeListValue.get<std::vector<sdbus::ObjectPath>>();
            } catch (const sdbus::Error&) {
            }
          }
          if (activePaths.empty()) {
            kLog.debug("DeactivateConnection({}): no active connections", tag);
            m_emitOnNextRefresh = true;
            refresh();
            return;
          }

          auto lookup = std::make_shared<DeactivateLookup>();
          lookup->pending = static_cast<int>(activePaths.size());

          auto onLookupComplete = [this, lifetimeToken, lookup, tag] {
            if (lifetimeToken.expired()) {
              return;
            }
            if (--lookup->pending == 0 && !lookup->dispatched) {
              kLog.debug("DeactivateConnection({}): no matching active connection", tag);
              m_emitOnNextRefresh = true;
              refresh();
            }
          };

          for (const auto& activePath : activePaths) {
            try {
              auto active =
                  std::shared_ptr<sdbus::IProxy>(sdbus::createProxy(m_bus.connection(), kNmBusName, activePath));
              const std::string activePathStr{activePath};
              active->callMethodAsync("GetAll")
                  .onInterface(kPropertiesInterface)
                  .withArguments(kNmActiveConnectionInterface)
                  .uponReplyInvoke(
                      [this, lifetimeToken, active, lookup, activePathStr, profilePaths, tag, onLookupComplete](
                          std::optional<sdbus::Error> getAllErr, // NOLINT(performance-unnecessary-value-param)
                          std::map<std::string, sdbus::Variant> properties
                      ) {
                        if (lifetimeToken.expired()) {
                          return;
                        }
                        if (!getAllErr.has_value() && !lookup->dispatched) {
                          std::string profilePath;
                          if (auto connIt = properties.find("Connection"); connIt != properties.end()) {
                            try {
                              profilePath = connIt->second.get<sdbus::ObjectPath>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                          std::uint32_t state = 0U;
                          if (auto stateIt = properties.find("State"); stateIt != properties.end()) {
                            try {
                              state = stateIt->second.get<std::uint32_t>();
                            } catch (const sdbus::Error&) {
                            }
                          }
                          // Also abort a connection stuck activating, otherwise a
                          // connection that lost its link can never be turned off
                          // from the UI.
                          const bool deactivatable =
                              state == kNmActiveConnectionStateActivated || state == kNmActiveConnectionStateActivating;
                          if (profilePaths.contains(profilePath) && deactivatable) {
                            lookup->dispatched = true;
                            try {
                              pollen::dbus::interactiveCall(*m_nm, kNmInterface, "DeactivateConnection")
                                  .withArguments(sdbus::ObjectPath{activePathStr})
                                  .uponReplyInvoke([this, lifetimeToken, activePathStr,
                                                    tag](std::optional<sdbus::Error> deactivateErr) {
                                    if (lifetimeToken.expired()) {
                                      return;
                                    }
                                    if (deactivateErr.has_value()) {
                                      kLog.warn(
                                          "DeactivateConnection({}) failed active={}: {}", tag, activePathStr,
                                          deactivateErr->what()
                                      );
                                    } else {
                                      kLog.info("deactivated {} connection active={}", tag, activePathStr);
                                    }
                                    m_emitOnNextRefresh = true;
                                    refresh();
                                  });
                            } catch (const sdbus::Error& e) {
                              kLog.warn(
                                  "DeactivateConnection({}) dispatch failed active={}: {}", tag, activePathStr, e.what()
                              );
                            }
                          }
                        }
                        onLookupComplete();
                      }
                  );
            } catch (const sdbus::Error&) {
              onLookupComplete();
            }
          }
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("DeactivateConnection({}) lookup dispatch failed: {}", tag, e.what());
    return false;
  }
}

bool NetworkManagerService::canActivateWiredConnection() const noexcept { return !m_saved.snapshot().wired.empty(); }

bool NetworkManagerService::activateWiredConnection() {
  if (m_state.kind == NetworkConnectivity::Wired && m_state.connected) {
    return true;
  }
  if (m_saved.snapshot().wired.empty()) {
    return false;
  }
  // The saved list is sorted by object path, which says nothing about which
  // profile can actually activate — try each in turn until one succeeds.
  auto candidates = std::make_shared<std::vector<std::string>>(m_saved.snapshot().wired);
  tryActivateWiredConnection(candidates, 0);
  return true;
}

void NetworkManagerService::tryActivateWiredConnection(
    const std::shared_ptr<std::vector<std::string>>& candidates, std::size_t index
) {
  if (index >= candidates->size()) {
    kLog.warn("ActivateConnection(wired) failed for all {} saved profiles", candidates->size());
    m_emitOnNextRefresh = true;
    refresh();
    return;
  }
  const std::string connectionPath = (*candidates)[index];
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    pollen::dbus::interactiveCall(*m_nm, kNmInterface, "ActivateConnection")
        .withArguments(sdbus::ObjectPath{connectionPath}, sdbus::ObjectPath{"/"}, sdbus::ObjectPath{"/"})
        .uponReplyInvoke([this, lifetimeToken, candidates, index,
                          connectionPath](std::optional<sdbus::Error> err, sdbus::ObjectPath activePath) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            // Typical error: "no suitable device" for a profile whose NIC is absent.
            kLog.warn("ActivateConnection(wired) failed path={}: {}", connectionPath, err->what());
            tryActivateWiredConnection(candidates, index + 1);
            return;
          }
          kLog.info(
              "activating wired connection path={} active={}", connectionPath, std::string(std::move(activePath))
          );
          m_emitOnNextRefresh = true;
          m_primary.requestRebind();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("ActivateConnection(wired) dispatch failed path={}: {}", connectionPath, e.what());
    tryActivateWiredConnection(candidates, index + 1);
  }
}

bool NetworkManagerService::canActivateCellularConnection() const noexcept {
  return !m_saved.snapshot().cellular.empty();
}

bool NetworkManagerService::activateCellularConnection() {
  if (m_state.cellularActive) {
    return true;
  }
  if (m_saved.snapshot().cellular.empty()) {
    return false;
  }
  // NM enables the modem as part of gsm activation, so this alone is enough to
  // go from modem-off to connected. Same candidate-walk as wired: object-path
  // order says nothing about which profile can actually activate.
  auto candidates = std::make_shared<std::vector<std::string>>(m_saved.snapshot().cellular);
  tryActivateCellularConnection(candidates, 0);
  return true;
}

void NetworkManagerService::tryActivateCellularConnection(
    const std::shared_ptr<std::vector<std::string>>& candidates, std::size_t index
) {
  if (index >= candidates->size()) {
    kLog.warn("ActivateConnection(cellular) failed for all {} saved profiles", candidates->size());
    m_emitOnNextRefresh = true;
    refresh();
    return;
  }
  const std::string connectionPath = (*candidates)[index];
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    pollen::dbus::interactiveCall(*m_nm, kNmInterface, "ActivateConnection")
        .withArguments(sdbus::ObjectPath{connectionPath}, sdbus::ObjectPath{"/"}, sdbus::ObjectPath{"/"})
        .uponReplyInvoke([this, lifetimeToken, candidates, index,
                          connectionPath](std::optional<sdbus::Error> err, sdbus::ObjectPath activePath) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("ActivateConnection(cellular) failed path={}: {}", connectionPath, err->what());
            tryActivateCellularConnection(candidates, index + 1);
            return;
          }
          kLog.info(
              "activating cellular connection path={} active={}", connectionPath, std::string(std::move(activePath))
          );
          m_emitOnNextRefresh = true;
          m_primary.requestRebind();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("ActivateConnection(cellular) dispatch failed path={}: {}", connectionPath, e.what());
    tryActivateCellularConnection(candidates, index + 1);
  }
}

void NetworkManagerService::setWirelessEnabled(bool enabled, WirelessEnabledCompletion onComplete) {
  if (!available()) {
    if (onComplete) {
      onComplete(false);
    }
    return;
  }
  if (enabled) {
    const RfkillSwitchResult rfkillResult = setRfkillSoftBlocked(RfkillDeviceType::Wlan, false);
    if (rfkillResult.hardBlocked) {
      kLog.warn("setWirelessEnabled: wlan rfkill reports a hard block");
    }
    if (!rfkillResult.success) {
      kLog.warn("setWirelessEnabled: rfkill unblock failed ({}), trying NetworkManager anyway", rfkillResult.detail);
    }
  }
  if (enabled != m_state.wirelessEnabled) {
    m_pendingLocalWirelessEnabled = enabled;
  }
  auto completion = std::make_shared<WirelessEnabledCompletion>(std::move(onComplete));
  m_pendingWirelessCompletions.push_back(completion);
  auto complete = [this, completion](bool success) {
    auto callback = std::move(*completion);
    std::erase(m_pendingWirelessCompletions, completion);
    if (callback) {
      callback(success);
    }
  };
  // Async: the write is polkit-gated; a sync call can block the main loop
  // while authorization is pending.
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    pollen::dbus::interactiveCall(*m_nm, kPropertiesInterface, "Set")
        .withArguments(kNmInterface, "WirelessEnabled", sdbus::Variant{enabled})
        .uponReplyInvoke([this, lifetimeToken, enabled, complete](std::optional<sdbus::Error> err) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            if (m_pendingLocalWirelessEnabled == enabled) {
              m_pendingLocalWirelessEnabled.reset();
            }
            kLog.warn("WirelessEnabled write failed: {}", err->what());
            complete(false);
            return;
          }
          m_emitOnNextRefresh = true;
          refresh();
          complete(true);
        });
  } catch (const sdbus::Error& e) {
    if (m_pendingLocalWirelessEnabled == enabled) {
      m_pendingLocalWirelessEnabled.reset();
    }
    kLog.warn("WirelessEnabled write dispatch failed: {}", e.what());
    complete(false);
  }
}

void NetworkManagerService::disconnect() {
  if (m_state.kind == NetworkConnectivity::Wired
      && !m_primary.activeDevicePath().empty()
      && m_primary.activeDevicePath() != "/") {
    // DeactivateConnection can be immediately undone by a wired profile's
    // autoconnect policy. Device.Disconnect keeps the device down until the
    // user manually activates it again.
    const std::string devicePath = m_primary.activeDevicePath();
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    try {
      auto device = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{devicePath})
      );
      pollen::dbus::interactiveCall(*device, kNmDeviceInterface, "Disconnect")
          .uponReplyInvoke([this, lifetimeToken, device, devicePath](std::optional<sdbus::Error> err) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (err.has_value()) {
              kLog.warn("Device.Disconnect failed path={}: {}", devicePath, err->what());
            } else {
              kLog.info("disconnected wired device path={}", devicePath);
            }
            m_emitOnNextRefresh = true;
            m_primary.requestRebind();
          });
      return;
    } catch (const sdbus::Error& e) {
      kLog.warn("Device.Disconnect dispatch failed path={}: {}", devicePath, e.what());
    }
  }

  if (m_primary.activeConnectionPath().empty() || m_primary.activeConnectionPath() == "/") {
    return;
  }
  // Async: DeactivateConnection on a system-owned profile is gated by polkit,
  // and a sync call would freeze the main loop while the polkit agent prompts
  // (or while polkit waits for an agent to register). Fire-and-forget here.
  const std::string activePath = m_primary.activeConnectionPath();
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    pollen::dbus::interactiveCall(*m_nm, kNmInterface, "DeactivateConnection")
        .withArguments(sdbus::ObjectPath{activePath})
        .uponReplyInvoke([this, lifetimeToken, activePath](std::optional<sdbus::Error> err) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("DeactivateConnection failed path={}: {}", activePath, err->what());
          } else {
            kLog.info("deactivated connection path={}", activePath);
          }
          m_emitOnNextRefresh = true;
          m_primary.requestRebind();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("DeactivateConnection dispatch failed: {}", e.what());
  }
}

void NetworkManagerService::forgetSsid(const std::string& ssid) {
  if (!available() || ssid.empty()) {
    return;
  }
  // Tear down the live connection before deleting the saved profile, so a
  // subsequent reconnect attempt cannot silently reuse the still-active
  // connection (which would skip the password prompt). Async — see disconnect().
  if (m_state.kind == NetworkConnectivity::Wireless && m_state.connected && m_state.ssid == ssid) {
    disconnect();
  }
  // The final refresh rebuilds the UI (no Forget button, no active tint) without
  // waiting for an NM PropertiesChanged signal to land.
  m_saved.forget(ssid, [this] { refresh(); });
}

void NetworkManagerService::setConnectionPriority(const std::string& ssid, std::int32_t priority) {
  if (available()) {
    m_saved.setPriority(ssid, priority, [this] { refresh(); });
  }
}

bool NetworkManagerService::hasSavedConnection(const std::string& ssid) const {
  // An SSID still activating has only an in-memory profile; it is not saved yet.
  return !ssid.empty() && !m_apActivator.hasPending(ssid) && m_saved.snapshot().wifi.contains(ssid);
}

std::optional<std::int32_t> NetworkManagerService::connectionPriority(const std::string& ssid) const {
  if (!hasSavedConnection(ssid)) {
    return std::nullopt;
  }
  return m_saved.snapshot().wifi.at(ssid).priority;
}

void NetworkManagerService::readStateAsync(const std::function<void(NetworkState)>& onComplete) {
  NetworkState seed;
  seed.scanning = m_wifi.scanning();
  seed.vpnConnected = m_activeConnections.anyVpnConnected();
  seed.cellularActive = m_activeConnections.anyCellularActive();
  seed.hotspotActive = m_wifi.hotspotActive();
  const bool vpnFromList = std::ranges::any_of(m_activeConnections.vpnConnections(), &VpnConnectionInfo::active);
  m_primary.readState(std::move(seed), vpnFromList, onComplete);
}

NetworkChangeOrigin NetworkManagerService::consumeWirelessEnabledChangeOrigin(bool enabled) {
  if (!m_pendingLocalWirelessEnabled.has_value()) {
    return NetworkChangeOrigin::External;
  }
  const bool matchesLocalRequest = *m_pendingLocalWirelessEnabled == enabled;
  m_pendingLocalWirelessEnabled.reset();
  return matchesLocalRequest ? NetworkChangeOrigin::Pollen : NetworkChangeOrigin::External;
}

void NetworkManagerService::addProfileStatus(pollen::desktop::ipc::network::Status& status) const {
  status.managed = true;
  status.operation = m_profileOperation;
  status.result = m_profileResult;
  for (const auto& [uuid, saved] : m_saved.snapshot().profiles) {
    status.profiles.push_back(saved.profile);
  }
}

std::expected<void, std::string> NetworkManagerService::saveProfile(const pollen::desktop::ipc::network::Edit& edit) {
  namespace wire = pollen::desktop::ipc::network;
  if (m_profileResult == wire::pending) {
    return std::unexpected("network save in progress");
  }
  const auto& profiles = m_saved.snapshot().profiles;
  auto it = profiles.find(edit.original.uuid);
  if (it == profiles.end() || it->second.profile != edit.original) {
    return std::unexpected(wire::stale);
  }
  m_profileOperation = edit.token;
  m_profileResult = wire::pending;
  m_saved.update(it->second, edit.updated, [this](std::string result) {
    m_profileResult = std::move(result);
    refresh();
  });
  return {};
}

bool NetworkManagerService::checkConnectivity() {
  if (!available() || !m_state.portal || m_checking) {
    return false;
  }
  const std::weak_ptr<int> lifetime = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("CheckConnectivity")
        .onInterface(kNmInterface)
        .uponReplyInvoke([this, lifetime](std::optional<sdbus::Error> error, std::uint32_t) {
          if (lifetime.expired()) {
            return;
          }
          m_checking = false;
          if (error) {
            kLog.warn("Checking connectivity failed: {}", error->what());
            notify::error(
                i18n::tr("notifications.internal.network"), i18n::tr("control-center.network.portal"),
                i18n::tr("control-center.network.portal-check-failed")
            );
          }
          m_emitOnNextRefresh = true;
          refresh();
        });
    m_checking = true;
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("Could not check connectivity: {}", e.what());
    return false;
  }
}

void NetworkManagerService::updatePortalNotice(const NetworkState& next) {
  auto* notifications = notify::instance();
  if (!notifications || (m_state.portal && next.portal && m_state.portal->connection == next.portal->connection)) {
    return;
  }
  if (m_portalNotice != 0) {
    notifications->close(std::exchange(m_portalNotice, 0));
  }
  if (!next.portal) {
    return;
  }
  NotificationRequest request;
  request.origin = NotificationOrigin::Internal;
  request.appName = i18n::tr("notifications.internal.network");
  request.summary = i18n::tr("control-center.network.portal");
  request.body = i18n::tr("control-center.network.portal-detail");
  if (!next.portal->uri.empty()) {
    const std::weak_ptr<int> lifetime = m_lifetimeToken;
    request.actions = {"sign-in", i18n::tr("control-center.network.sign-in")};
    request.actionHandler = [this, lifetime,
                             connection = next.portal->connection](const std::string&, const std::string& token) {
      if (!lifetime.expired() && m_state.portal && m_state.portal->connection == connection) {
        signIn(token);
      }
    };
  }
  m_portalNotice = notifications->addOrReplace(std::move(request));
}
