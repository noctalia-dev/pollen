#include "dbus/network/nm_ap_activator.h"

#include "core/log.h"
#include "dbus/network/network_manager_security.h"
#include "dbus/network/nm_dbus.h"
#include "dbus/network/nm_saved_connections.h"
#include "dbus/system_bus.h"
#include "i18n/i18n.h"
#include "notification/notifications.h"

#include <sdbus-c++/IProxy.h>

using namespace nm_dbus;

namespace {

  constexpr Logger kLog("network");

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

} // namespace

struct NmApActivator::PendingActivation {
  std::string ssid;
  std::string connectionPath;
  std::unique_ptr<sdbus::IProxy> activeProxy;
  // NM emits the device's StateChanged(Failed, reason) before it deactivates the
  // active connection, so the reason is known by the time Deactivated arrives.
  // Unset means the activation ended without a failure (user cancel, replaced).
  std::unique_ptr<sdbus::IProxy> deviceProxy;
  std::optional<std::uint32_t> failureReason;
};

NmApActivator::NmApActivator(
    SystemBus& bus, const std::unique_ptr<sdbus::IProxy>& nm, NmSavedConnections& saved,
    std::function<void()> onRefresh, std::function<void()> onUserActionSettled
)
    : m_bus(bus), m_nm(nm), m_saved(saved), m_onRefresh(std::move(onRefresh)),
      m_onUserActionSettled(std::move(onUserActionSettled)) {}

NmApActivator::~NmApActivator() = default;

void NmApActivator::clear() {
  m_lifetimeToken = std::make_shared<int>(0);
  m_pending.clear();
  m_retired.clear();
}

void NmApActivator::releaseRetired() { m_retired.clear(); }

bool NmApActivator::hasPending(const std::string& ssid) const {
  for (const auto& [activePath, pending] : m_pending) {
    (void)activePath;
    if (pending != nullptr && pending->ssid == ssid) {
      return true;
    }
  }
  return false;
}

bool NmApActivator::activateSaved(const AccessPointInfo& ap) {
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
              addAndActivate(ap, std::nullopt);
            } else {
              notifyConnectFailed(ap.ssid, connectRequestErrorBody(*err));
              m_onUserActionSettled();
            }
            return;
          }
          kLog.info("activating ap ssid={} active={}", ap.ssid, std::string(activePath));
          // The saved profile is not ours to persist or delete; watch only to report failure.
          watch(ap.ssid, ap.devicePath, std::string(), activePath);
          m_onUserActionSettled();
        });
    return true;
  } catch (const sdbus::Error& e) {
    kLog.debug("ActivateConnection(/) dispatch failed for ssid={}: {}", ap.ssid, e.what());
  }
  return false;
}

bool NmApActivator::addAndActivate(
    const AccessPointInfo& ap, const std::optional<std::string>& psk,
    const std::optional<network_enterprise::EnterpriseCredentials>& credentials
) {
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
    watch(ssid, devicePath, connectionPath, activePath);
    m_onUserActionSettled();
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

void NmApActivator::watch(
    const std::string& ssid, const std::string& devicePath, const std::string& connectionPath,
    const std::string& activePath
) {
  if (activePath.empty() || activePath == "/") {
    return;
  }
  try {
    auto pending = std::make_unique<PendingActivation>();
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
          auto it = m_pending.find(activePath);
          if (it != m_pending.end()) {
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
            handleState(activePath, stateIt->second.get<std::uint32_t>());
          } catch (const sdbus::Error&) {
          }
        });

    auto* activeProxy = pending->activeProxy.get();
    m_pending[activePath] = std::move(pending);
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
            handleState(activePath, value.get<std::uint32_t>());
          } catch (const sdbus::Error&) {
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("pending ap activation watch failed ssid={} active={}: {}", ssid, activePath, e.what());
  }
}

void NmApActivator::handleState(const std::string& activePath, std::uint32_t state) {
  auto it = m_pending.find(activePath);
  if (it == m_pending.end()) {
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
  m_retired.push_back(std::move(it->second));
  m_pending.erase(it);
  if (state == kNmActiveConnectionStateActivated) {
    kLog.info("ap activation succeeded ssid={} conn={}", ssid, connectionPath);
    m_saved.persistToDisk(connectionPath, ssid, m_onRefresh);
  } else {
    kLog.info("ap activation did not complete ssid={} conn={}", ssid, connectionPath);
    if (failureReason.has_value()) {
      kLog.warn("ap activation failed ssid={} device-reason={}", ssid, *failureReason);
      notifyConnectFailed(ssid, connectFailureBody(*failureReason));
    }
    m_saved.deleteUnsaved(connectionPath, ssid, m_onRefresh);
  }
  m_onRefresh();
}
