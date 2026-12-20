#pragma once

#include "core/timer_manager.h"

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <string>

class SessionBus;

namespace sdbus {
  class IProxy;
} // namespace sdbus

// Finds org.mpris.MediaPlayer2.* names on the session bus: follows NameOwnerChanged, lists names at
// start (plus a few startup passes for players that register late), and retries with backoff when
// listing fails. Appeared names are handed out one per loop tick.
class MprisDiscovery {
public:
  MprisDiscovery(
      SessionBus& bus, std::function<void(const std::string&)> onAppeared,
      std::function<void(const std::string&)> onVanished
  );
  ~MprisDiscovery();

  MprisDiscovery(const MprisDiscovery&) = delete;
  MprisDiscovery& operator=(const MprisDiscovery&) = delete;

  void start();
  // Lists bus names again; every MPRIS name found is reported as appeared.
  void discover();
  // Rediscovers after a backoff delay that doubles up to 30s; no-op while one is pending.
  void scheduleRecovery();
  void resetRecoveryBackoff();

private:
  void registerBusSignals();
  void scheduleDiscoveryDrain();
  void scheduleStartupRediscovery();

  std::unique_ptr<sdbus::IProxy> m_dbusProxy;
  std::function<void(const std::string&)> m_onAppeared;
  std::function<void(const std::string&)> m_onVanished;
  std::deque<std::string> m_pendingDiscoveryBusNames;
  int m_startupRediscoveryPassesRemaining = 4;
  Timer m_recoveryTimer;
  std::chrono::milliseconds m_recoveryBackoffMs{500};
  bool m_discoveryDrainScheduled = false;
  std::shared_ptr<void> m_aliveGuard = std::make_shared<int>(0);
};
