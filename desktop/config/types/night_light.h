#pragma once

#include <cstdint>

struct NightLightConfig {
  static constexpr std::int32_t kNightMin = 2000;
  static constexpr std::int32_t kNightMax = 6500;
  static constexpr std::int32_t kDayMin = 4000;
  static constexpr std::int32_t kDayMax = 7500;
  // Day temperature must be higher than night temperature by at least this much.
  static constexpr std::int32_t kTemperatureGap = 100;
  static_assert(kDayMin - kTemperatureGap >= kNightMin);

  bool enabled = false;
  bool force = false;
  std::int32_t dayTemperature = 6500;
  std::int32_t nightTemperature = 4000;

  bool operator==(const NightLightConfig&) const = default;
};
