#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

namespace luciole {
  // Estimates live 3-second speed and an EWMA-smoothed ETA rate from main-loop byte samples.
  // Clears the ETA rate once no bytes advance for a full window so stalled transfers never keep stale ETAs.
  class TransferRateMeter {
  public:
    using Clock = std::chrono::steady_clock;
    struct Reading {
      std::optional<std::uint64_t> live;
      std::optional<std::uint64_t> smoothed;
    };

    Reading sample(std::uint64_t bytes) { return sampleAt(Clock::now(), bytes); }
    Reading sampleAt(Clock::time_point now, std::uint64_t bytes);
    void reset();

  private:
    std::optional<std::uint64_t> smoothedValue() const;
    static constexpr auto kSampleGap = std::chrono::milliseconds(100);
    static constexpr auto kWindow = std::chrono::seconds(3);
    static constexpr double kEtaTauSeconds = 12.0;
    std::deque<std::pair<Clock::time_point, std::uint64_t>> m_samples;
    std::optional<std::uint64_t> m_rate;
    std::optional<double> m_etaRate;
    std::optional<Clock::time_point> m_lastSmoothAt;
    std::uint64_t m_lastBytes = 0;
    std::optional<Clock::time_point> m_lastProgressAt;
  };
} // namespace luciole
