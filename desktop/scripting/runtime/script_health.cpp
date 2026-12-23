#include "scripting/runtime/script_health.h"

#include <cstddef>

namespace scripting {

  namespace {
    constexpr auto kTimeoutWindow = std::chrono::seconds(60);
    constexpr int kMaxConsecutiveTimeouts = 3;
    constexpr std::size_t kMaxTimeoutsPerWindow = 5;
    constexpr auto kCrashWindow = std::chrono::seconds(60);
    constexpr std::size_t kMaxHardErrorsPerWindow = 5;
  } // namespace

  std::optional<ScriptHealth::Failure> ScriptHealth::record(bool ok, bool timedOut, TimePoint now) {
    const bool wasUnhealthy = m_unhealthy;
    if (timedOut) {
      ++m_consecutiveTimeouts;
      m_timeouts.push_back(now);
      std::erase_if(m_timeouts, [now](const auto& ts) { return now - ts > kTimeoutWindow; });
      if (m_consecutiveTimeouts >= kMaxConsecutiveTimeouts || m_timeouts.size() >= kMaxTimeoutsPerWindow) {
        m_unhealthy = true;
      }
    } else {
      m_consecutiveTimeouts = 0;
      if (!ok) {
        m_errors.push_back(now);
        std::erase_if(m_errors, [now](const auto& ts) { return now - ts > kCrashWindow; });
        if (m_errors.size() >= kMaxHardErrorsPerWindow) {
          m_unhealthy = true;
        }
      }
    }

    if (!m_unhealthy || wasUnhealthy) {
      return std::nullopt;
    }
    return timedOut ? Failure::Timeouts : Failure::Errors;
  }

} // namespace scripting
