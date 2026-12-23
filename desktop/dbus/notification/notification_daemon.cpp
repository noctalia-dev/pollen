#include "dbus/notification/notification_daemon.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/notification/notification_poll_source.h"
#include "dbus/notification/notification_service.h"
#include "dbus/session_bus.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"

#include <exception>
#include <string>

namespace {
  constexpr Logger kLog("app");
} // namespace

NotificationDaemon::NotificationDaemon(
    SessionBus& bus, const ConfigService& config, NotificationManager& notifications, NotificationPollSource& pollSource
)
    : m_bus(bus), m_config(config), m_notifications(notifications), m_pollSource(pollSource) {
  watchBusName();
  sync();
}

NotificationDaemon::~NotificationDaemon() = default;

void NotificationDaemon::sync() {
  const bool enabled = m_config.config().notification.enableDaemon;
  const bool enabledChanged = !m_enabled.has_value() || *m_enabled != enabled;
  m_enabled = enabled;

  if (!enabled) {
    if (m_service != nullptr) {
      kLog.info("notification daemon disabled by config");
    }
    m_pollSource.setDbusService(nullptr);
    m_service.reset();
    m_initFailed = false;
    return;
  }

  if (m_service != nullptr) {
    if (m_service->isHealthy()) {
      m_initFailed = false;
      return;
    }
    kLog.info("notification daemon connection lost; re-registering");
    m_pollSource.setDbusService(nullptr);
    m_service.reset();
  }

  if (m_initFailed && !enabledChanged) {
    return;
  }

  try {
    m_service = std::make_unique<NotificationService>(m_bus, m_notifications);
    m_pollSource.setDbusService(m_service.get());
    m_initFailed = false;
    kLog.info("listening on org.freedesktop.Notifications");
  } catch (const std::exception& ownerError) {
    kLog.warn("notifications disabled: {}", ownerError.what());
    m_service.reset();
    m_pollSource.setDbusService(nullptr);
    m_initFailed = true;
    m_notifications.addInternal(
        "Pollen Desktop", i18n::tr("notifications.internal.dbus-disabled"), ownerError.what(), Urgency::Low
    );
  }
}

void NotificationDaemon::watchBusName() {
  m_busNameWatch = sdbus::createProxy(
      m_bus.connection(), sdbus::ServiceName{"org.freedesktop.DBus"}, sdbus::ObjectPath{"/org/freedesktop/DBus"}
  );
  m_busNameWatch->uponSignal("NameOwnerChanged")
      .onInterface("org.freedesktop.DBus")
      .call([this](const std::string& name, const std::string& /*oldOwner*/, const std::string& /*newOwner*/) {
        if (name != notification_dbus::kFreedesktopNotificationsBusName) {
          return;
        }
        DeferredCall::callLater([this] {
          m_initFailed = false;
          sync();
        });
      });
}
