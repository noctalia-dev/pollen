#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace umbriel {

  // Sample one 100 Hz touchpad report behind the frame so we can interpolate without predicting past a stop.
  class SwipeMotion {
  public:
    bool pending() const { return m_count > 1; }
    void reset() { m_count = 0; }

    void push(double position, double timeMsec) {
      if (m_count && timeMsec - latest().timeMsec > 2 * kDelayMsec) {
        reset();
      }
      if (m_count && timeMsec == latest().timeMsec) {
        m_samples[m_head].position = position;
        return;
      }
      m_head = (m_head + 1) % m_samples.size();
      m_samples[m_head] = {position, timeMsec};
      if (m_count < m_samples.size()) {
        ++m_count;
      }
    }

    double sample(double frameMsec) {
      const double time = frameMsec - kDelayMsec;
      if (time >= latest().timeMsec) {
        m_count = 1;
        return latest().position;
      }
      auto right = m_head;
      for (std::size_t i = 1; i < m_count; ++i) {
        const auto left = (right + m_samples.size() - 1) % m_samples.size();
        const auto& a = m_samples[left];
        const auto& b = m_samples[right];
        if (time >= a.timeMsec) {
          return std::lerp(a.position, b.position, (time - a.timeMsec) / (b.timeMsec - a.timeMsec));
        }
        right = left;
      }
      return m_samples[right].position;
    }

  private:
    struct Sample {
      double position;
      double timeMsec;
    };
    const Sample& latest() const { return m_samples[m_head]; }
    static constexpr double kDelayMsec = 10.0;
    std::array<Sample, 4> m_samples{};
    std::size_t m_head = 0;
    std::size_t m_count = 0;
  };

} // namespace umbriel
