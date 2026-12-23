#pragma once

#include "scripting/runtime/script_event.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>

namespace scripting {

  // The events waiting for one script: coalescing, the update rate limit, the queue bound and the stop sequence.
  // Exactly one drain task may run at a time, and the mailbox knows whether one is scheduled. Not synchronized:
  // ScriptRuntime guards it with its mutex.
  class ScriptMailbox {
  public:
    using TimePoint = std::chrono::steady_clock::time_point;

    enum class Post : std::uint8_t {
      Refused,
      // Queued, or folded into something already queued or running.
      Accepted,
      // Queued, and the caller must start a drain task.
      AcceptedNeedsDrain,
    };

    // A ReloadEvent starts a new generation and drops everything queued before it.
    Post post(ScriptEventPayload event, TimePoint now);
    // Replaces the queue with a StopEvent and refuses everything after it.
    Post postStop(StopEvent stop);

    // The next event for the drain task, or nullopt when that task is done.
    std::optional<ScriptEvent> take();
    // The drain task finished an UpdateEvent, so the next one is welcome.
    void updateFinished() { m_updateRunning = false; }
    // The drain task handled the StopEvent and is done.
    void close();

    void setUpdateInterval(std::chrono::milliseconds interval) { m_updateInterval = interval; }
    // Counts loads. A result tagged with an older generation is stale.
    std::uint64_t generation() const noexcept { return m_generation; }
    bool accepting() const noexcept { return m_phase == Phase::Open; }
    bool closed() const noexcept { return m_phase == Phase::Closed; }

  private:
    enum class Phase : std::uint8_t {
      Open,
      Stopping,
      Closed,
    };

    Post push(ScriptEventPayload event);

    std::deque<ScriptEvent> m_queue;
    std::uint64_t m_generation = 0;
    std::chrono::milliseconds m_updateInterval{250};
    TimePoint m_lastUpdateAccepted;
    Phase m_phase = Phase::Open;
    bool m_drainScheduled = false;
    bool m_updateQueued = false;
    bool m_updateRunning = false;
  };

} // namespace scripting
