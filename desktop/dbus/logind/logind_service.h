#pragma once

#include <chrono>
#include <functional>
#include <memory>

class SystemBus;

namespace sdbus {
  class IProxy;
}

class LogindService {
public:
  using PrepareForSleepCallback = std::function<void(bool sleeping)>;
  using SessionLockCallback = std::function<void()>;

  explicit LogindService(SystemBus& bus);
  ~LogindService();

  void setPrepareForSleepCallback(PrepareForSleepCallback callback);
  void setLockCallback(SessionLockCallback callback);

  void setSessionLockIntegrationEnabled(bool enabled);
  // Sleep-delay inhibit for lock-before-suspend. Released when session lock integration is off.
  void setLockBeforeSuspendEnabled(bool enabled);
  void setSessionLockedHint(bool locked);

  bool supportsIdleInhibit() const noexcept;
  bool hasIdleInhibit() const noexcept;
  bool acquireIdleInhibit();
  void releaseIdleInhibit();

  bool hasSleepDelayInhibit() const noexcept;
  std::chrono::milliseconds sleepDelayBudget() const noexcept;
  bool acquireSleepDelayInhibit();
  void releaseSleepDelayInhibit();

private:
  static constexpr std::chrono::milliseconds kFallbackSleepDelay = std::chrono::seconds(4);
  void ensureSessionLockMonitor();

  SystemBus& m_bus;
  std::unique_ptr<sdbus::IProxy> m_managerProxy;
  std::unique_ptr<sdbus::IProxy> m_sessionProxy;
  bool m_sessionLockIntegrationEnabled = false;
  bool m_preparingForSleep = false;
  PrepareForSleepCallback m_prepareForSleepCallback;
  SessionLockCallback m_lockCallback;
  std::chrono::milliseconds m_sleepDelayBudget = kFallbackSleepDelay;
  int m_idleInhibitFd = -1;
  int m_sleepDelayInhibitFd = -1;
};
