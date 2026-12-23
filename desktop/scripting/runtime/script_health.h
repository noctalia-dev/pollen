#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace scripting {

  // Decides when a misbehaving script stops receiving events. Two independent budgets feed the verdict: repeated
  // CPU-budget overruns (a script that won't yield) and repeated hard errors (a script that keeps throwing, including
  // hitting the VM memory ceiling). Not synchronized: ScriptRuntime guards it with its mutex.
  class ScriptHealth {
  public:
    using TimePoint = std::chrono::steady_clock::time_point;

    enum class Failure : std::uint8_t {
      Timeouts,
      Errors,
    };

    // Counts a finished call. Returns what tripped the verdict, once per unhealthy episode.
    std::optional<Failure> record(bool ok, bool timedOut, TimePoint now);
    // A reloaded script starts over.
    void reset() { *this = {}; }
    // Stays set until reset().
    bool unhealthy() const noexcept { return m_unhealthy; }

  private:
    std::vector<TimePoint> m_timeouts;
    std::vector<TimePoint> m_errors;
    int m_consecutiveTimeouts = 0;
    bool m_unhealthy = false;
  };

} // namespace scripting
