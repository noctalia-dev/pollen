#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace moon {

  struct Phase {
    std::size_t index; // Eight phases, starting at new moon.
    bool waxing;
    double illuminated;
    std::size_t nextIndex;
    std::chrono::sys_seconds next;
  };

  // Meeus, Astronomical Algorithms, ch. 48. Keep the elongation unwrapped so
  // that the next quarter can be found across the end of a lunar cycle.
  inline double elongation(std::chrono::sys_seconds time) {
    using namespace std::chrono;
    constexpr auto epoch = sys_days{2000y / January / 1} + 12h;
    const double t = duration<double, days::period>(time - epoch).count() / 36525.0;
    const double d = 297.8501921 + t * (445267.1114034 - 0.0018819 * t);
    const double sun = 357.5291092 + t * (35999.0502909 - 0.0001536 * t);
    const double moon = 134.9633964 + t * (477198.8675055 + 0.0087414 * t);
    const auto sine = [](double degrees) { return std::sin(degrees * std::numbers::pi / 180.0); };
    return d
        + 6.289 * sine(moon)
        - 2.100 * sine(sun)
        + 1.274 * sine(2 * d - moon)
        + 0.658 * sine(2 * d)
        + 0.214 * sine(2 * moon)
        + 0.110 * sine(d);
  }

  inline Phase phaseAt(std::chrono::sys_seconds time) {
    using namespace std::chrono;
    const double angle = elongation(time);
    const double cycle = angle - 360.0 * std::floor(angle / 360.0);
    const auto quarter = static_cast<std::size_t>(cycle / 90.0);
    // Name the primary phases for roughly one day around the instant.
    const double offset = std::fmod(cycle, 90.0);
    const auto index = (quarter * 2 + (offset < 6 ? 0 : offset > 84 ? 2 : 1)) % 8;
    const double target = 90 * (std::floor(angle / 90) + 1);
    auto low = time;
    auto high = time + days{10};
    while (high - low > 1min) {
      const auto mid = low + (high - low) / 2;
      if (elongation(mid) < target) {
        low = mid;
      } else {
        high = mid;
      }
    }
    return {index, cycle < 180, (1 - std::cos(cycle * std::numbers::pi / 180)) / 2, (quarter * 2 + 2) % 8, high};
  }

} // namespace moon
