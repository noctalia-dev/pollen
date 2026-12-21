#include "system/moon_phase.h"
#include "test_check.h"

#include <array>
#include <chrono>
#include <cmath>

int main() {
  using namespace std::chrono;
  // US Naval Observatory, Dates of Primary Phases of the Moon, December 2026 (UT).
  constexpr std::array times{
      sys_days{2026y / December / 1} + 6h + 8min, sys_days{2026y / December / 9} + 52min,
      sys_days{2026y / December / 17} + 5h + 42min, sys_days{2026y / December / 24} + 1h + 28min,
      sys_days{2026y / December / 30} + 18h + 59min
  };
  constexpr std::array light{0.5, 0.0, 0.5, 1.0, 0.5};
  for (std::size_t i = 0; i < times.size(); ++i) {
    const auto phase = moon::phaseAt(times[i]);
    TEST_CHECK(phase.index == (6 + i * 2) % 8);
    TEST_CHECK(std::abs(phase.illuminated - light[i]) < 0.01);
    const auto before = moon::phaseAt(times[i] - days{3});
    TEST_CHECK(before.index == (phase.index + 7) % 8);
    TEST_CHECK(before.waxing == (before.index < 4));
    TEST_CHECK(before.nextIndex == phase.index);
    TEST_CHECK(abs(before.next - times[i]) < 1h);
  }
  const auto early = moon::phaseAt(sys_days{1990y / January / 1});
  TEST_CHECK(early.index < 8 && early.nextIndex < 8);
}
