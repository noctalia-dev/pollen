#include "dbus/mpris/mpris_discovery.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/session_bus.h"

#include <sdbus-c++/IProxy.h>

namespace {

  constexpr Logger kLog("mpris");
  constexpr auto kDbusInterface = "org.freedesktop.DBus";
  const sdbus::ServiceName kDbusName{"org.freedesktop.DBus"};
  const sdbus::ObjectPath kDbusPath{"/org/freedesktop/DBus"};

  bool is_mpris_bus_name(std::string_view name) { return name.starts_with("org.mpris.MediaPlayer2."); }

} // namespace

MprisDiscovery::MprisDiscovery(
    SessionBus& bus, std::function<void(const std::string&)> onAppeared,
    std::function<void(const std::string&)> onVanished
)
    : m_dbusProxy(sdbus::createProxy(bus.connection(), kDbusName, kDbusPath)), m_onAppeared(std::move(onAppeared)),
      m_onVanished(std::move(onVanished)) {}

MprisDiscovery::~MprisDiscovery() = default;

void MprisDiscovery::start() {
  registerBusSignals();
  discover();
  scheduleStartupRediscovery();
}

void MprisDiscovery::resetRecoveryBackoff() { m_recoveryBackoffMs = std::chrono::milliseconds{500}; }

void MprisDiscovery::registerBusSignals() {
  m_dbusProxy->uponSignal("NameOwnerChanged")
      .onInterface(kDbusInterface)
      .call([this](const std::string& name, const std::string& old_owner, const std::string& new_owner) {
        if (!is_mpris_bus_name(name)) {
          return;
        }

        kLog.debug(R"(name owner changed name={} old_owner="{}" new_owner="{}")", name, old_owner, new_owner);

        if (new_owner.empty()) {
          m_onVanished(name);
        } else {
          m_onAppeared(name);
        }
      });
}

void MprisDiscovery::discover() {
  try {
    const std::weak_ptr<void> aliveGuard = m_aliveGuard;
    m_dbusProxy->callMethodAsync("ListNames")
        .onInterface(kDbusInterface)
        .uponReplyInvoke([this, aliveGuard](std::optional<sdbus::Error> err, const std::vector<std::string>& names) {
          if (aliveGuard.expired()) {
            return;
          }
          if (err.has_value()) {
            kLog.warn("discover players failed err={}", err->what());
            scheduleRecovery();
            return;
          }

          m_pendingDiscoveryBusNames.clear();
          for (const auto& name : names) {
            if (is_mpris_bus_name(name)) {
              m_pendingDiscoveryBusNames.push_back(name);
            }
          }
          scheduleDiscoveryDrain();
        });
  } catch (const sdbus::Error& e) {
    kLog.warn("discover players failed err={}", e.what());
    scheduleRecovery();
    return;
  }
}

void MprisDiscovery::scheduleDiscoveryDrain() {
  if (m_discoveryDrainScheduled || m_pendingDiscoveryBusNames.empty()) {
    return;
  }

  m_discoveryDrainScheduled = true;
  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  DeferredCall::callLater([this, aliveGuard] {
    m_discoveryDrainScheduled = false;
    if (aliveGuard.expired() || m_pendingDiscoveryBusNames.empty()) {
      return;
    }

    const std::string busName = std::move(m_pendingDiscoveryBusNames.front());
    m_pendingDiscoveryBusNames.pop_front();
    m_onAppeared(busName);

    if (!m_pendingDiscoveryBusNames.empty()) {
      scheduleDiscoveryDrain();
    }
  });
}

void MprisDiscovery::scheduleStartupRediscovery() {
  if (m_startupRediscoveryPassesRemaining <= 0) {
    return;
  }

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  DeferredCall::callLater([this, aliveGuard] {
    if (aliveGuard.expired()) {
      return;
    }
    discover();
    --m_startupRediscoveryPassesRemaining;
    if (m_startupRediscoveryPassesRemaining > 0) {
      scheduleStartupRediscovery();
    }
  });
}

void MprisDiscovery::scheduleRecovery() {
  if (m_recoveryTimer.active()) {
    return;
  }

  static constexpr std::chrono::milliseconds kMaxBackoff{30'000};
  const auto delay = m_recoveryBackoffMs;
  m_recoveryBackoffMs = std::min(m_recoveryBackoffMs * 2, kMaxBackoff);

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  m_recoveryTimer.start(delay, [this, aliveGuard] {
    if (aliveGuard.expired()) {
      return;
    }
    discover();
  });
}
