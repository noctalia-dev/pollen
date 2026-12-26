#pragma once

#include "core/poll_source.h"
#include "core/timer_manager.h"
#include "shell/session/session_action_runner.h"
#include "umbriel-ipc/client.h"
#include "umbriel-ipc/event_connection.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class LogindService;

// The compositor owns lock state. This main-loop source owns the work waiting for it.
class SessionLockCoordinator final : public PollSource {
public:
  enum class Failure { Lock, LockAndSuspend, Suspend, Wake };
  struct Callbacks {
    std::function<void(bool locked, bool edge)> setLocked;
    std::function<void()> releaseFade;
    std::function<void(Failure)> report;
  };

  SessionLockCoordinator(SessionActionRunner& runner, LogindService* logind, Callbacks callbacks);
  void syncPolicy(bool lockBeforeSuspend);
  bool request(SessionRequest action);
  void prepareForSleep(bool sleeping);
  int pollTimeoutMs() const override;
  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

private:
  struct Pending {
    std::uint64_t id;
    std::chrono::milliseconds deadline;
    bool suspend;
    bool confirmed = false;
  };

  void doAddPollFds(std::vector<pollfd>& fds) override;
  void snapshot(pollen::umbriel::ipc::LockSnapshot state);
  void reset();
  bool waitForLock(bool suspend, std::chrono::milliseconds deadline);
  void confirm();
  void finish(bool secure);
  bool launch(bool optOut);
  void applyPolicy();

  SessionActionRunner& m_runner;
  LogindService* m_logind;
  Callbacks m_callbacks;
  pollen::umbriel::ipc::EventConnection m_events;
  std::optional<pollen::umbriel::ipc::LockSnapshot> m_last;
  std::optional<bool> m_locked;
  pollen::umbriel::ipc::HintOwner m_hintOwner = pollen::umbriel::ipc::HintOwner::None;
  bool m_lockBeforeSuspend = true;
  bool m_sleeping = false;
  bool m_warnOnResume = false;
  bool m_launching = false;
  std::chrono::milliseconds m_optOutUntil{};
  std::optional<Pending> m_pending;
  Timer m_timeout;
  std::uint64_t m_attempt = 0;
  std::uint64_t m_launch = 0;
  std::shared_ptr<int> m_alive = std::make_shared<int>();
};
