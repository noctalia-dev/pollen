#include "operations/transfer/transfer_rate.h"

#include <algorithm>
#include <cmath>
#include <limits>

luciole::TransferRateMeter::Reading luciole::TransferRateMeter::sampleAt(Clock::time_point now, std::uint64_t bytes) {
  if (!m_samples.empty() && now - m_samples.back().first < kSampleGap) {
    return {m_rate, smoothedValue()};
  }
  if (!m_lastProgressAt || bytes > m_lastBytes) {
    m_lastBytes = bytes;
    m_lastProgressAt = now;
  }
  m_samples.emplace_back(now, bytes);
  while (m_samples.size() > 1 && now - m_samples.front().first > kWindow) {
    m_samples.pop_front();
  }
  // Every older sample aged out, so the last rate describes a past moment.
  if (m_samples.size() == 1) {
    m_rate.reset();
    m_etaRate.reset();
    m_lastSmoothAt.reset();
  }
  const auto span = std::chrono::duration_cast<std::chrono::microseconds>(now - m_samples.front().first).count();
  if (m_samples.size() > 1 && span >= 400000) {
    const auto spanUs = static_cast<std::uint64_t>(span);
    const std::uint64_t delta = bytes >= m_samples.front().second ? bytes - m_samples.front().second : 0;
    constexpr std::uint64_t kMicrosPerSec = 1000000U;
    const std::uint64_t whole = delta / spanUs;
    const std::uint64_t rem = delta % spanUs;
    const std::uint64_t current = whole >= std::numeric_limits<std::uint64_t>::max() / kMicrosPerSec
        ? std::numeric_limits<std::uint64_t>::max()
        : whole * kMicrosPerSec + (rem * kMicrosPerSec) / spanUs;
    m_rate = current;
    if (current == 0) {
      // Clear stale ETA once bytes have not advanced for a full window.
      if (m_lastProgressAt && now - *m_lastProgressAt >= kWindow) {
        m_etaRate.reset();
        m_lastSmoothAt.reset();
      }
    } else if (!m_etaRate || !m_lastSmoothAt) {
      m_etaRate = static_cast<double>(current);
      m_lastSmoothAt = now;
    } else {
      const double dt = std::chrono::duration<double>(now - *m_lastSmoothAt).count();
      const double alpha = 1.0 - std::exp(-std::clamp(dt, 0.0, 30.0) / kEtaTauSeconds);
      m_etaRate = *m_etaRate + alpha * (static_cast<double>(current) - *m_etaRate);
      m_lastSmoothAt = now;
    }
  }
  return {m_rate, smoothedValue()};
}

void luciole::TransferRateMeter::reset() {
  m_samples.clear();
  m_rate.reset();
  m_etaRate.reset();
  m_lastSmoothAt.reset();
  m_lastBytes = 0;
  m_lastProgressAt.reset();
}

std::optional<std::uint64_t> luciole::TransferRateMeter::smoothedValue() const {
  if (!m_etaRate || !std::isfinite(*m_etaRate) || *m_etaRate < 0.5) {
    return {};
  }
  constexpr double kTwoPow64 = 0x1p64;
  const double rounded = std::round(*m_etaRate);
  if (rounded >= kTwoPow64) {
    return std::numeric_limits<std::uint64_t>::max();
  }
  return static_cast<std::uint64_t>(rounded);
}
