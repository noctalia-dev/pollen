#include "dbus/network/network_manager_service.h"

#include "core/log.h"
#include "dbus/network/network_manager_security.h"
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

  void notifyConnectFailed(const std::string& ssid, std::string body) {
    notify::error(
        i18n::tr("notifications.internal.network"),
        i18n::tr("notifications.internal.network-connect-failed-title", "ssid", ssid), std::move(body)
    );
  }

  // Body for a connect request NetworkManager rejected before activation began.
  std::string connectRequestErrorBody(const sdbus::Error& err) {
    const auto& name = err.getName();
    if (name == sdbus::Error::Name{"org.freedesktop.NetworkManager.PermissionDenied"}) {
      return i18n::tr("notifications.internal.network-connect-failed-permission");
    }
    if (name == sdbus::Error::Name{"org.freedesktop.DBus.Error.NoReply"}
        || name == sdbus::Error::Name{"org.freedesktop.DBus.Error.Timeout"}) {
      return i18n::tr("notifications.internal.network-connect-failed-no-reply");
    }
    return err.getMessage();
  }

  // Body for an activation that started and then failed on the device.
  std::string connectFailureBody(std::uint32_t deviceReason) {
    switch (deviceReason) {
    case kNmDeviceStateReasonNoSecrets:
    case kNmDeviceStateReasonSupplicantDisconnect:
      return i18n::tr("notifications.internal.network-connect-failed-auth");
    case kNmDeviceStateReasonSupplicantTimeout:
      return i18n::tr("notifications.internal.network-connect-failed-timeout");
    case kNmDeviceStateReasonSsidNotFound:
      return i18n::tr("notifications.internal.network-connect-failed-not-found");
    case kNmDeviceStateReasonIpConfigUnavailable:
    case kNmDeviceStateReasonDhcpStartFailed:
    case kNmDeviceStateReasonDhcpError:
    case kNmDeviceStateReasonDhcpFailed:
      return i18n::tr("notifications.internal.network-connect-failed-ip");
    default:
      return i18n::tr("notifications.internal.network-connect-failed-generic");
    }
  }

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

  // Tracks in-flight async refresh operations so we only emit state changes after all complete.
  struct PendingRefresh {
    std::vector<AccessPointInfo> capturedAps;
    std::vector<VpnConnectionInfo> capturedVpns;
    NmSavedConnections::Snapshot capturedSaved;
    int pendingOps = 0;
  };

  // Best physical (ethernet/wifi) device with an active connection found so far.
  struct PhysicalPrimaryScan {
    std::string connectionPath;
    std::string devicePath;
    int score = 0;
    int pending = 0;
    std::function<void(std::string, std::string)> done;
  };

  struct DeactivateLookup {
    bool dispatched = false;
    int pending = 0;
  };

} // namespace

struct NetworkManagerService::PendingAccessPointActivation {
  std::string ssid;
  std::string connectionPath;
  std::unique_ptr<sdbus::IProxy> activeProxy;
  // NM emits the device's StateChanged(Failed, reason) before it deactivates the
  // active connection, so the reason is known by the time Deactivated arrives.
  // Unset means the activation ended without a failure (user cancel, replaced).
  std::unique_ptr<sdbus::IProxy> deviceProxy;
  std::optional<std::uint32_t> failureReason;
};

NetworkManagerService::NetworkManagerService(SystemBus& bus)
    : m_bus(bus), m_saved(bus), m_activeConnections(bus, m_nm, [this] { refresh(); }),
      m_wifi(
          bus, m_nm, [this] { refresh(); },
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
            || changedProperties.contains("Connectivity")) {
          requestRebind();
        }
        if (wirelessEnabled == true) {
          m_wifi.wirelessEnabledChanged(true);
        }
      });

  requestRebind();
  requestScan();
}

void NetworkManagerService::detach() {
  if (m_nm == nullptr) {
    return;
  }
  // A new NetworkManager instance numbers its objects afresh, and replies still in flight from the old
  // one must not land in the new state: expire them together with every proxy and cached path.
  m_lifetimeToken = std::make_shared<int>(0);
  m_nm.reset();
  m_activeConnection.reset();
  m_activeDevice.reset();
  m_activeAp.reset();
  m_wifi.clear();
  m_activeConnections.clear();
  m_pendingApActivations.clear();
  m_retiredApActivations.clear();
  m_activeConnectionPath.clear();
  m_activeDevicePath.clear();
  m_activeApPath.clear();
  m_saved.clear();
  m_refreshInFlight = false;
  m_refreshQueued = false;
  m_rebindInFlight = false;
  m_rebindQueued = false;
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
      m_retiredApActivations.clear();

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
  if (hasSavedConnection(ap.ssid)) {
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    try {
      m_nm->callMethodAsync("ActivateConnection")
          .onInterface(kNmInterface)
          .withArguments(sdbus::ObjectPath{"/"}, sdbus::ObjectPath{ap.devicePath}, sdbus::ObjectPath{ap.path})
          .uponReplyInvoke([this, lifetimeToken,
                            ap](std::optional<sdbus::Error> err, const sdbus::ObjectPath& activePath) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (err.has_value()) {
              kLog.debug("ActivateConnection(/) failed for ssid={}: {}; trying AddAndActivate", ap.ssid, err->what());
              if (!ap.requiresCredentials()) {
                addAndActivateAccessPoint(ap, std::nullopt);
              } else {
                notifyConnectFailed(ap.ssid, connectRequestErrorBody(*err));
                m_emitOnNextRefresh = true;
                refresh();
              }
              return;
            }
            kLog.info("activating ap ssid={} active={}", ap.ssid, std::string(activePath));
            // The saved profile is not ours to persist or delete; watch only to report failure.
            watchPendingAccessPointActivation(ap.ssid, ap.devicePath, std::string(), activePath);
            m_emitOnNextRefresh = true;
            refresh();
          });
      return true;
    } catch (const sdbus::Error& e) {
      kLog.debug("ActivateConnection(/) dispatch failed for ssid={}: {}", ap.ssid, e.what());
    }
  }

  if (ap.requiresCredentials()) {
    return false;
  }
  return addAndActivateAccessPoint(ap, std::nullopt);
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
  return addAndActivateAccessPoint(ap, psk);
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
  return addAndActivateAccessPoint(ap, std::nullopt, credentials);
}

bool NetworkManagerService::addAndActivateAccessPoint(
    const AccessPointInfo& ap, const std::optional<std::string>& psk,
    const std::optional<network_enterprise::EnterpriseCredentials>& credentials
) {
  if (!available()) {
    return false;
  }
  ConnectionSettings settings;
  if (ap.secured) {
    // Minimal secured-wifi settings — NM fills in ssid from the specific_object.
    // OWE uses key-mgmt owe with no psk (Enhanced Open is passwordless).
    settings["802-11-wireless-security"]["key-mgmt"] =
        sdbus::Variant{std::string(network_manager_security::keyManagementName(ap.keyManagement))};
    if (psk.has_value() && ap.keyManagement != network_manager_security::KeyManagement::Owe) {
      settings["802-11-wireless-security"]["psk"] = sdbus::Variant{*psk};
    }
    if (credentials.has_value()) {
      // PMF is left to NM: it negotiates what the AP requires, and pinning a value
      // here would only be a guess about the other end.
      const auto eap = network_enterprise::buildEapSetting(*credentials);
      auto& eapSettings = settings["802-1x"];
      eapSettings["eap"] = sdbus::Variant{eap.eap};
      eapSettings["identity"] = sdbus::Variant{eap.identity};
      eapSettings["phase2-auth"] = sdbus::Variant{eap.phase2Auth};
      eapSettings["password"] = sdbus::Variant{eap.password};
      if (!eap.anonymousIdentity.empty()) {
        eapSettings["anonymous-identity"] = sdbus::Variant{eap.anonymousIdentity};
      }
      // The two trust anchors are mutually exclusive: a pinned file replaces the
      // system store rather than adding to it.
      if (eap.systemCaCerts) {
        eapSettings["system-ca-certs"] = sdbus::Variant{true};
      } else {
        eapSettings["ca-cert"] = sdbus::Variant{eap.caCert};
      }
      if (!eap.domainSuffixMatch.empty()) {
        eapSettings["domain-suffix-match"] = sdbus::Variant{eap.domainSuffixMatch};
      }
    }
  }
  const sdbus::ObjectPath devicePath{ap.devicePath};
  const sdbus::ObjectPath apPath{ap.path};
  const std::string ssid = ap.ssid;
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;

  auto onActivated = [this, ssid, devicePath](const std::string& connectionPath, const std::string& activePath) {
    kLog.info("add+activate ap ssid={} conn={} active={}", ssid, connectionPath, activePath);
    watchPendingAccessPointActivation(ssid, devicePath, connectionPath, activePath);
    m_emitOnNextRefresh = true;
    refresh();
  };

  auto fallback = [this, lifetimeToken, settings, devicePath, apPath, ssid, onActivated] {
    try {
      m_nm->callMethodAsync("AddAndActivateConnection")
          .onInterface(kNmInterface)
          .withArguments(settings, devicePath, apPath)
          .uponReplyInvoke([lifetimeToken, ssid, onActivated](
                               std::optional<sdbus::Error> err, const sdbus::ObjectPath& connectionPath,
                               const sdbus::ObjectPath& activePath
                           ) {
            if (lifetimeToken.expired()) {
              return;
            }
            if (err.has_value()) {
              kLog.warn("AddAndActivateConnection failed ssid={} err={}", ssid, err->what());
              notifyConnectFailed(ssid, connectRequestErrorBody(*err));
              return;
            }
            onActivated(connectionPath, activePath);
          });
    } catch (const sdbus::Error& e) {
      kLog.warn("AddAndActivateConnection dispatch failed ssid={} err={}", ssid, e.what());
      notifyConnectFailed(ssid, connectRequestErrorBody(e));
    }
  };

  try {
    const VariantMap options{{"persist", sdbus::Variant{std::string("memory")}}};
    m_nm->callMethodAsync("AddAndActivateConnection2")
        .onInterface(kNmInterface)
        .withArguments(settings, devicePath, apPath, options)
        .uponReplyInvoke([lifetimeToken, ssid, onActivated, fallback](
                             std::optional<sdbus::Error> err, const sdbus::ObjectPath& connectionPath,
                             const sdbus::ObjectPath& activePath, const VariantMap& /*result*/
                         ) {
          if (lifetimeToken.expired()) {
            return;
          }
          if (err.has_value()) {
            if (err->getName() == sdbus::Error::Name{"org.freedesktop.DBus.Error.UnknownMethod"}) {
              kLog.debug(
                  "AddAndActivateConnection2 unavailable for ssid={}; falling back to AddAndActivateConnection", ssid
              );
              fallback();
            } else {
              kLog.warn("AddAndActivateConnection2 failed ssid={} err={}", ssid, err->what());
              notifyConnectFailed(ssid, connectRequestErrorBody(*err));
            }
            return;
          }
          onActivated(connectionPath, activePath);
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.warn("AddAndActivateConnection2 dispatch failed ssid={} err={}", ssid, e.what());
    notifyConnectFailed(ssid, connectRequestErrorBody(e));
    return false;
  }
}

void NetworkManagerService::watchPendingAccessPointActivation(
    const std::string& ssid, const std::string& devicePath, const std::string& connectionPath,
    const std::string& activePath
) {
  if (activePath.empty() || activePath == "/") {
    return;
  }
  try {
    auto pending = std::make_unique<PendingAccessPointActivation>();
    pending->ssid = ssid;
    pending->connectionPath = connectionPath;
    pending->activeProxy = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{activePath});
    pending->deviceProxy = sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{devicePath});

    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    pending->deviceProxy->uponSignal("StateChanged")
        .onInterface(kNmDeviceInterface)
        .call([this, lifetimeToken,
               activePath](std::uint32_t newState, std::uint32_t /*oldState*/, std::uint32_t reason) {
          if (lifetimeToken.expired() || newState != kNmDeviceStateFailed) {
            return;
          }
          auto it = m_pendingApActivations.find(activePath);
          if (it != m_pendingApActivations.end()) {
            it->second->failureReason = reason;
          }
        });

    pending->activeProxy->uponSignal("PropertiesChanged")
        .onInterface(kPropertiesInterface)
        .call([this, lifetimeToken, activePath](
                  const std::string& interfaceName, const std::map<std::string, sdbus::Variant>& changedProperties,
                  const std::vector<std::string>& /*invalidatedProperties*/
              ) {
          if (lifetimeToken.expired() || interfaceName != kNmActiveConnectionInterface) {
            return;
          }
          auto stateIt = changedProperties.find("State");
          if (stateIt == changedProperties.end()) {
            return;
          }
          try {
            handlePendingAccessPointActivationState(activePath, stateIt->second.get<std::uint32_t>());
          } catch (const sdbus::Error&) {
          }
        });

    auto* activeProxy = pending->activeProxy.get();
    m_pendingApActivations[activePath] = std::move(pending);
    activeProxy->callMethodAsync("Get")
        .onInterface(kPropertiesInterface)
        .withArguments(kNmActiveConnectionInterface, "State")
        .uponReplyInvoke([this, lifetimeToken,
                          activePath](
                             std::optional<sdbus::Error> err, // NOLINT(performance-unnecessary-value-param)
                             const sdbus::Variant& value
                         ) {
          if (lifetimeToken.expired() || err.has_value()) {
            return;
          }
          try {
            handlePendingAccessPointActivationState(activePath, value.get<std::uint32_t>());
          } catch (const sdbus::Error&) {
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("pending ap activation watch failed ssid={} active={}: {}", ssid, activePath, e.what());
  }
}

void NetworkManagerService::handlePendingAccessPointActivationState(
    const std::string& activePath, std::uint32_t state
) {
  auto it = m_pendingApActivations.find(activePath);
  if (it == m_pendingApActivations.end()) {
    return;
  }
  if (state != kNmActiveConnectionStateActivated && state != kNmActiveConnectionStateDeactivated) {
    return;
  }
  const std::string ssid = it->second->ssid;
  const std::string connectionPath = it->second->connectionPath;
  const std::optional<std::uint32_t> failureReason = it->second->failureReason;
  // We may be inside this activation proxy's own signal/reply handler, so its
  // destruction is deferred to the next refresh completion.
  m_retiredApActivations.push_back(std::move(it->second));
  m_pendingApActivations.erase(it);
  if (state == kNmActiveConnectionStateActivated) {
    kLog.info("ap activation succeeded ssid={} conn={}", ssid, connectionPath);
    m_saved.persistToDisk(connectionPath, ssid, [this] { refresh(); });
  } else {
    kLog.info("ap activation did not complete ssid={} conn={}", ssid, connectionPath);
    if (failureReason.has_value()) {
      kLog.warn("ap activation failed ssid={} device-reason={}", ssid, *failureReason);
      notifyConnectFailed(ssid, connectFailureBody(*failureReason));
    }
    m_saved.deleteUnsaved(connectionPath, ssid, [this] { refresh(); });
  }
  refresh();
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
    m_nm->callMethodAsync("ActivateConnection")
        .onInterface(kNmInterface)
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
                              m_nm->callMethodAsync("DeactivateConnection")
                                  .onInterface(kNmInterface)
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
    m_nm->callMethodAsync("ActivateConnection")
        .onInterface(kNmInterface)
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
          requestRebind();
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
    m_nm->callMethodAsync("ActivateConnection")
        .onInterface(kNmInterface)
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
          requestRebind();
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
    m_nm->setPropertyAsync("WirelessEnabled")
        .onInterface(kNmInterface)
        .toValue(enabled)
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
  if (m_state.kind == NetworkConnectivity::Wired && !m_activeDevicePath.empty() && m_activeDevicePath != "/") {
    // DeactivateConnection can be immediately undone by a wired profile's
    // autoconnect policy. Device.Disconnect keeps the device down until the
    // user manually activates it again.
    const std::string devicePath = m_activeDevicePath;
    const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
    try {
      auto device = std::shared_ptr<sdbus::IProxy>(
          sdbus::createProxy(m_bus.connection(), kNmBusName, sdbus::ObjectPath{devicePath})
      );
      device->callMethodAsync("Disconnect")
          .onInterface(kNmDeviceInterface)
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
            requestRebind();
          });
      return;
    } catch (const sdbus::Error& e) {
      kLog.warn("Device.Disconnect dispatch failed path={}: {}", devicePath, e.what());
    }
  }

  if (m_activeConnectionPath.empty() || m_activeConnectionPath == "/") {
    return;
  }
  // Async: DeactivateConnection on a system-owned profile is gated by polkit,
  // and a sync call would freeze the main loop while the polkit agent prompts
  // (or while polkit waits for an agent to register). Fire-and-forget here.
  const std::string activePath = m_activeConnectionPath;
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  try {
    m_nm->callMethodAsync("DeactivateConnection")
        .onInterface(kNmInterface)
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
          requestRebind();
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
  if (ssid.empty()) {
    return false;
  }
  for (const auto& [activePath, pending] : m_pendingApActivations) {
    (void)activePath;
    if (pending != nullptr && pending->ssid == ssid) {
      return false;
    }
  }
  return m_saved.snapshot().wifi.contains(ssid);
}

std::optional<std::int32_t> NetworkManagerService::connectionPriority(const std::string& ssid) const {
  if (!hasSavedConnection(ssid)) {
    return std::nullopt;
  }
  return m_saved.snapshot().wifi.at(ssid).priority;
}

void NetworkManagerService::requestRebind() {
  if (!available()) {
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
    refresh();
  }
}

void NetworkManagerService::resolvePhysicalPrimary(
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

void NetworkManagerService::adoptActiveConnection(const std::string& connectionPath, const std::string& devicePath) {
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
  refresh();
  if (m_rebindQueued) {
    m_rebindQueued = false;
    requestRebind();
  }
}

void NetworkManagerService::rebindActiveDevice(const std::string& devicePath) {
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
              refresh();
            }
          } else if (interfaceName == kNmDeviceWirelessInterface && changedProperties.contains("ActiveAccessPoint")) {
            std::string apPath;
            try {
              apPath = changedProperties.at("ActiveAccessPoint").get<sdbus::ObjectPath>();
            } catch (const sdbus::Error&) {
            }
            rebindActiveAccessPoint(apPath);
            refresh();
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
          refresh();
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("device wireless probe failed {}: {}", normalized, e.what());
  }
}

void NetworkManagerService::rebindActiveAccessPoint(const std::string& apPath) {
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
            refresh();
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("AP proxy failed: {}", e.what());
    m_activeAp.reset();
  }
}

void NetworkManagerService::readStateAsync(const std::function<void(NetworkState)>& onComplete) {
  const std::weak_ptr<int> lifetimeToken = m_lifetimeToken;
  auto next = std::make_shared<NetworkState>();
  next->scanning = m_wifi.scanning();
  next->vpnConnected = m_activeConnections.anyVpnConnected();
  next->cellularActive = m_activeConnections.anyCellularActive();
  next->hotspotActive = m_wifi.hotspotActive();

  bool vpnFromList = false;
  for (const auto& vpn : m_activeConnections.vpnConnections()) {
    if (vpn.active) {
      vpnFromList = true;
      break;
    }
  }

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

NetworkChangeOrigin NetworkManagerService::consumeWirelessEnabledChangeOrigin(bool enabled) {
  if (!m_pendingLocalWirelessEnabled.has_value()) {
    return NetworkChangeOrigin::External;
  }
  const bool matchesLocalRequest = *m_pendingLocalWirelessEnabled == enabled;
  m_pendingLocalWirelessEnabled.reset();
  return matchesLocalRequest ? NetworkChangeOrigin::Noctalia : NetworkChangeOrigin::External;
}
