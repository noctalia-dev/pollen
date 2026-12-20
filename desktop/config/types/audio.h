#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct AudioConfig {
  std::vector<std::string> applicationVolumeSinks;
  bool colorizeIcons = false;
  bool enableOverdrive = false;
  bool enableSounds = true;
  bool enableVolumeSounds = true;
  bool enableNotificationSounds = true;
  bool enablePowerSounds = true;
  bool enableScreenshotSounds = true;
  float soundVolume = 0.5F;
  std::string soundTheme = "freedesktop";
  std::int32_t spectrumFrameRate = 60;

  bool operator==(const AudioConfig&) const = default;
};

// Normalized volume ceiling: overdrive raises it to 150%.
inline float maxAudioVolume(const AudioConfig& audio) noexcept { return audio.enableOverdrive ? 1.5F : 1.0F; }
