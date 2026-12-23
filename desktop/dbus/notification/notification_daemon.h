#pragma once

#include <memory>
#include <optional>

class ConfigService;
class NotificationDBusHost;
class NotificationManager;
class NotificationPollSource;
class SessionBus;

namespace sdbus {
  class IProxy;
}

// Serves org.freedesktop.Notifications while [notification] enables it. Registers again when the bus name changes
// owner, and gives up after a failure until then or until the setting changes.
class NotificationDaemon {
public:
  NotificationDaemon(
      SessionBus& bus, const ConfigService& config, NotificationManager& notifications,
      NotificationPollSource& pollSource
  );
  ~NotificationDaemon();

  NotificationDaemon(const NotificationDaemon&) = delete;
  NotificationDaemon& operator=(const NotificationDaemon&) = delete;

  // Starts or stops the service to match the config.
  void sync();

private:
  void watchBusName();

  SessionBus& m_bus;
  const ConfigService& m_config;
  NotificationManager& m_notifications;
  NotificationPollSource& m_pollSource;
  std::optional<bool> m_enabled;
  bool m_initFailed = false;
  std::unique_ptr<NotificationDBusHost> m_service;
  std::unique_ptr<sdbus::IProxy> m_busNameWatch;
};
