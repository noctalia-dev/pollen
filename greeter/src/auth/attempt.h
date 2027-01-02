#pragma once

#include <cstdint>
#include <ctime>

namespace greeter::pam {
  inline constexpr std::int64_t kTimeoutMs = 60'000;

  inline std::int64_t bootMs() {
    timespec time{};
    if (::clock_gettime(CLOCK_BOOTTIME, &time) < 0) {
      return -1;
    }
    return time.tv_sec * 1000 + time.tv_nsec / 1'000'000;
  }

  // A short suspend can end well before the usual authentication timeout.
  // BOOTTIME includes sleep, while MONOTONIC excludes it.
  class AttemptClock {
  public:
    bool awake() const {
      const auto now = sleepTime();
      return m_start >= 0 && now >= 0 && now - m_start < kResumeThresholdMs;
    }

    // Clock errors invalidate authentication, but must never trigger a camera scan.
    bool consumeResume() {
      if (m_start < 0 || awake()) {
        return false;
      }
      // Recheck in case the process was descheduled between the clock reads.
      const auto now = sleepTime();
      if (now < 0 || now - m_start < kResumeThresholdMs) {
        return false;
      }
      m_start = now;
      return true;
    }

  private:
    static constexpr std::int64_t kResumeThresholdMs = 100;

    static std::int64_t sleepTime() {
      timespec boot{}, running{};
      if (::clock_gettime(CLOCK_MONOTONIC, &running) != 0 || ::clock_gettime(CLOCK_BOOTTIME, &boot) != 0) {
        return -1;
      }
      return (boot.tv_sec - running.tv_sec) * 1000 + (boot.tv_nsec - running.tv_nsec) / 1'000'000;
    }

    std::int64_t m_start = sleepTime();
  };

  inline constexpr auto kActiveTerminal = "/sys/class/tty/tty0/active";
} // namespace greeter::pam
