#include "shell/session/session_lock_coordinator.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/logind/logind_service.h"

#include <algorithm>
#include <ctime>
#include <utility>

namespace {
  namespace ipc = pollen::umbriel::ipc;
  using namespace std::chrono_literals;
  using ipc::HintOwner;
  using ipc::LockState;
  constexpr Logger kLog("session_lock");
  constexpr auto kTimeout = 5s;

  // Unlike steady_clock, this includes time spent asleep. A late event cannot qualify on resume.
  std::chrono::milliseconds bootTime() {
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);
    return std::chrono::seconds(now.tv_sec)
        + std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::nanoseconds(now.tv_nsec));
  }
} // namespace

SessionLockCoordinator::SessionLockCoordinator(SessionActionRunner& runner, LogindService* logind, Callbacks callbacks)
    : m_runner(runner), m_logind(logind), m_callbacks(std::move(callbacks)),
      m_events({"session_lock"}, [this](std::string_view event, nlohmann::json&& data) {
        if (event == "reset" || event == "error") {
          reset();
          return true;
        }
        auto state = ipc::parseLockSnapshot(data);
        if (event != "session_lock" || !state) {
          kLog.warn("invalid lock subscription event");
          reset();
          return false;
        }
        snapshot(*state);
        return true;
      }) {}

int SessionLockCoordinator::pollTimeoutMs() const { return m_events.pollTimeoutMs(); }

void SessionLockCoordinator::doAddPollFds(std::vector<pollfd>& fds) {
  if (int fd = m_events.fd(); fd >= 0) {
    fds.push_back({fd, POLLIN, 0});
  }
}

void SessionLockCoordinator::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
  if (m_events.fd() < 0) {
    m_events.dispatch(0);
  } else if (startIdx < fds.size() && fds[startIdx].fd == m_events.fd()) {
    m_events.dispatch(fds[startIdx].revents);
  }
}

void SessionLockCoordinator::syncPolicy(bool lockBeforeSuspend) {
  if (m_lockBeforeSuspend != lockBeforeSuspend) {
    m_optOutUntil = {};
    m_lockBeforeSuspend = lockBeforeSuspend;
  }
  applyPolicy();
}

void SessionLockCoordinator::applyPolicy() {
  if (m_logind && !m_sleeping) {
    m_logind->setSessionLockIntegrationEnabled(m_hintOwner != HintOwner::None);
    m_logind->setLockBeforeSuspendEnabled(m_lockBeforeSuspend);
  }
}

void SessionLockCoordinator::reset() {
  m_last.reset();
  if (m_pending) {
    finish(false);
  }
}

void SessionLockCoordinator::snapshot(ipc::LockSnapshot state) {
  const bool initial = !m_last;
  if (m_last) {
    if (state.id < m_last->id) {
      return;
    }
    if (state.id == m_last->id
        && (state.state == m_last->state
            || m_last->state == LockState::Unlocked
            || state.state == LockState::Pending)) {
      return;
    }
  }
  m_last = state;
  if (initial || m_hintOwner != state.logind) {
    m_hintOwner = state.logind;
    applyPolicy();
  }
  if (state.state != LockState::Unlocked) {
    m_optOutUntil = {};
  }
  if (state.state != LockState::Pending) {
    const bool locked = state.state == LockState::Locked;
    const bool changed = m_locked != locked;
    if (changed || initial) {
      const bool edge = changed && (m_locked.has_value() || (!initial && locked));
      m_locked = locked;
      m_callbacks.setLocked(locked, edge);
      if (m_logind && m_hintOwner == HintOwner::Desktop) {
        m_logind->setSessionLockedHint(locked);
      }
    }
  }
  if (!m_pending || state.id < m_pending->id) {
    return;
  }
  if (state.id != m_pending->id || state.state == LockState::Unlocked) {
    finish(false);
  } else if (state.state == LockState::Locked) {
    confirm();
  }
}

bool SessionLockCoordinator::request(SessionRequest action) {
  const bool suspend = action != SessionRequest::Lock;
  if (m_sleeping || (suspend && m_launching)) {
    if (!m_pending) {
      m_callbacks.releaseFade();
    }
    return false;
  }
  if (!m_pending
      && (action == SessionRequest::SuspendUnlocked || (action == SessionRequest::Suspend && !m_lockBeforeSuspend))) {
    m_callbacks.releaseFade();
    return launch(action == SessionRequest::SuspendUnlocked && m_lockBeforeSuspend);
  }
  return waitForLock(suspend, bootTime() + kTimeout);
}

bool SessionLockCoordinator::waitForLock(bool suspend, std::chrono::milliseconds deadline) {
  m_optOutUntil = {};
  if (m_pending) {
    m_pending->suspend |= suspend;
    if (deadline >= m_pending->deadline) {
      return true;
    }
    m_pending->deadline = deadline;
  } else {
    ++m_attempt;
    const auto budget = std::clamp(deadline - bootTime(), 1ms, 500ms);
    const auto reply = ipc::lock(ipc::socketPath(), std::chrono::steady_clock::now() + budget);
    m_pending = Pending{.id = reply ? reply->id : 0, .deadline = deadline, .suspend = suspend};
    if (!reply
        || reply->state == LockState::Unlocked
        || m_events.fd() < 0
        || (m_last && (reply->id < m_last->id || (reply->id == m_last->id && m_last->state == LockState::Unlocked)))) {
      kLog.warn("lock request failed: {}", reply ? "no current lock confirmation stream" : reply.error());
      finish(false);
      return false;
    }
    if (reply->state == LockState::Locked) {
      confirm();
    }
  }
  const auto remaining = deadline - bootTime();
  if (remaining <= 0ms) {
    finish(false);
    return false;
  }
  m_timeout.start(remaining, [this] { finish(false); });
  return true;
}

void SessionLockCoordinator::confirm() {
  if (m_pending->confirmed) {
    return;
  }
  m_pending->confirmed = true;
  // A later unlock or disconnect may already be queued on the subscription socket.
  DeferredCall::callLater([this, alive = std::weak_ptr(m_alive), attempt = m_attempt] {
    if (alive.expired() || !m_pending || attempt != m_attempt) {
      return;
    }
    m_events.dispatch(POLLIN);
    if (m_pending && attempt == m_attempt) {
      finish(bootTime() < m_pending->deadline);
    }
  });
}

void SessionLockCoordinator::finish(bool secure) {
  m_timeout.stop();
  const bool suspend = m_pending->suspend;
  m_pending.reset();
  m_callbacks.releaseFade();
  if (!secure) {
    kLog.warn("session lock not confirmed");
  }
  if (m_sleeping) {
    if (secure) {
      m_warnOnResume = false;
    }
    m_logind->releaseSleepDelayInhibit();
  } else if (!secure) {
    m_callbacks.report(suspend ? Failure::LockAndSuspend : Failure::Lock);
  } else if (suspend) {
    launch(false);
  }
}

bool SessionLockCoordinator::launch(bool optOut) {
  m_launching = true;
  m_optOutUntil = optOut ? bootTime() + kTimeout : 0ms;
  const auto launchId = ++m_launch;
  if (m_runner.launchSuspend([this, alive = std::weak_ptr(m_alive), launchId](bool success) {
        DeferredCall::callLater([this, alive, launchId, success] {
          if (alive.expired() || launchId != m_launch) {
            return;
          }
          m_launching = false;
          if (!success) {
            m_optOutUntil = {};
            m_callbacks.report(Failure::Suspend);
          }
        });
      })) {
    return true;
  }
  m_launching = false;
  m_optOutUntil = {};
  m_callbacks.report(Failure::Suspend);
  return false;
}

void SessionLockCoordinator::prepareForSleep(bool sleeping) {
  if (!m_logind || sleeping == m_sleeping) {
    return;
  }
  if (sleeping) {
    if (m_hintOwner == HintOwner::None) {
      return;
    }
    m_sleeping = true;
    const bool optOut = bootTime() < std::exchange(m_optOutUntil, 0ms);
    if (m_pending) {
      m_pending->suspend = false;
    }
    if (!m_lockBeforeSuspend || optOut) {
      m_logind->releaseSleepDelayInhibit();
      return;
    }
    m_warnOnResume = true;
    waitForLock(false, bootTime() + m_logind->sleepDelayBudget());
    return;
  }

  if (m_pending) {
    m_timeout.stop();
    m_pending.reset();
    m_callbacks.releaseFade();
  }
  m_logind->releaseSleepDelayInhibit();
  m_sleeping = false;
  m_launching = false;
  ++m_launch;
  m_optOutUntil = {};
  applyPolicy();
  if (std::exchange(m_warnOnResume, false)) {
    kLog.warn("lock not confirmed before sleep");
    m_callbacks.report(Failure::Wake);
  }
}
