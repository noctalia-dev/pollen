#pragma once

#include "config/types/enum_option.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class BrightnessBackendPreference : std::uint8_t {
  Auto = 0,
  None = 1,
  Backlight = 2,
  Ddcutil = 3,
};

constexpr EnumOption<BrightnessBackendPreference> kBrightnessBackendPreferences[] = {
    {BrightnessBackendPreference::Auto, "auto", ""},
    {BrightnessBackendPreference::None, "none", ""},
    {BrightnessBackendPreference::Backlight, "backlight", ""},
    {BrightnessBackendPreference::Ddcutil, "ddcutil", ""},
};

struct BrightnessMonitorOverride {
  std::string match;
  std::optional<BrightnessBackendPreference> backend;
  std::optional<std::string> backlightDevice;    // sysfs device name or path, e.g. "intel_backlight"
  std::optional<std::int32_t> ddcBus;            // DDC bus number, e.g. 6 for i2c-6
  std::optional<float> scheduledDayBrightness;   // overrides the global day target (0.0 to 1.0)
  std::optional<float> scheduledNightBrightness; // overrides the global night target (0.0 to 1.0)
  bool operator==(const BrightnessMonitorOverride&) const = default;
};

struct BrightnessConfig {
  bool enableDdcutil = false;
  bool syncBrightnessOfAllMonitors = false;
  std::vector<std::string> ddcutilIgnoreMmids;
  std::vector<BrightnessMonitorOverride> monitorOverrides;
  float minimumBrightness = 0.0F;

  bool enableScheduledBrightness = false;
  float scheduledNightBrightness = 0.5F;
  float scheduledDayBrightness = 1.0F;

  bool operator==(const BrightnessConfig&) const = default;
};
