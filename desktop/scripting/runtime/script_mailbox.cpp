#include "scripting/runtime/script_mailbox.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxQueuedEvents = 64;

    template <typename Event> bool is(const ScriptEventPayload& event) { return std::holds_alternative<Event>(event); }

    bool droppable(const ScriptEventPayload& event) {
      const auto* call = std::get_if<CallEvent>(&event);
      return is<UpdateEvent>(event) || (call != nullptr && call->droppable);
    }
  } // namespace

  ScriptMailbox::Post ScriptMailbox::post(ScriptEventPayload event, TimePoint now) {
    if (!accepting()) {
      return Post::Refused;
    }

    if (is<ReloadEvent>(event)) {
      ++m_generation;
      m_queue.clear();
      m_updateQueued = false;
      m_updateRunning = false;
      m_lastUpdateAccepted = {};
      return push(std::move(event));
    }

    // Supersede an already-queued coalescing call on the same stream
    // with the newer payload instead of appending. Bounds the queue to a
    // single pending event per stream (e.g. onAudioSpectrum at 60Hz), so a
    // slow script can never accumulate stale spectrum frames, and callbacks
    // sharing a stream stay in true order: the newest state wins.
    if (const auto* call = std::get_if<CallEvent>(&event); call != nullptr && call->coalesceKey.has_value()) {
      const auto existing = std::ranges::find_if(m_queue, [call](const ScriptEvent& queued) {
        const auto* queuedCall = std::get_if<CallEvent>(&queued.payload);
        return queuedCall != nullptr && queuedCall->coalesceKey == call->coalesceKey;
      });
      if (existing != m_queue.end()) {
        existing->payload = std::move(event);
        return Post::Accepted;
      }
    }

    if (is<UpdateEvent>(event)) {
      if (m_updateQueued || m_updateRunning) {
        return Post::Accepted;
      }
      if (m_lastUpdateAccepted.time_since_epoch().count() != 0
          && now - m_lastUpdateAccepted
              < std::max(m_updateInterval - std::chrono::milliseconds(5), std::chrono::milliseconds(1))) {
        return Post::Accepted;
      }
      // Also counts when the full queue refuses it below: the next try waits for the interval.
      m_lastUpdateAccepted = now;
    }

    // A lost stream exit would leak its callback. The cap on live streams bounds how many there are.
    if (m_queue.size() >= kMaxQueuedEvents && !is<SoundLoadResultEvent>(event) && !is<StreamExitEvent>(event)) {
      if (droppable(event)) {
        return Post::Refused;
      }
      const auto victim =
          std::ranges::find_if(m_queue, [](const ScriptEvent& queued) { return droppable(queued.payload); });
      if (victim == m_queue.end()) {
        return Post::Refused;
      }
      if (is<UpdateEvent>(victim->payload)) {
        m_updateQueued = false;
      }
      m_queue.erase(victim);
    }

    if (is<UpdateEvent>(event)) {
      m_updateQueued = true;
    }
    return push(std::move(event));
  }

  ScriptMailbox::Post ScriptMailbox::postStop(StopEvent stop) {
    if (!accepting()) {
      return Post::Refused;
    }
    m_phase = Phase::Stopping;
    m_queue.clear();
    m_updateQueued = false;
    return push(stop);
  }

  ScriptMailbox::Post ScriptMailbox::push(ScriptEventPayload event) {
    m_queue.push_back({.generation = m_generation, .payload = std::move(event)});
    return std::exchange(m_drainScheduled, true) ? Post::Accepted : Post::AcceptedNeedsDrain;
  }

  std::optional<ScriptEvent> ScriptMailbox::take() {
    if (m_queue.empty()) {
      m_drainScheduled = false;
      return std::nullopt;
    }
    std::optional<ScriptEvent> event = std::move(m_queue.front());
    m_queue.pop_front();
    if (is<UpdateEvent>(event->payload)) {
      m_updateQueued = false;
      m_updateRunning = true;
    }
    return event;
  }

  void ScriptMailbox::close() {
    m_queue.clear();
    m_phase = Phase::Closed;
    m_drainScheduled = false;
  }

} // namespace scripting
