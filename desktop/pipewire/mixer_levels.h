#pragma once

#include <algorithm>
#include <optional>

struct StereoLevels {
  float left;
  float right;

  // WirePlumber's scalar is the first channel. Use the louder side as master so panning fully
  // right doesn't report silence or change the volume when returning to center (testStereoLevels).
  float volume() const { return std::max(left, right); }
  float balance() const { return volume() > 0.F ? (right - left) / volume() : 0.F; }

  static StereoLevels fromBalance(float volume, float balance) {
    return {volume * (1.F - std::max(balance, 0.F)), volume * (1.F + std::min(balance, 0.F))};
  }
};

struct MixerLevels {
  float volume = 0.F;
  bool muted = false;
  std::optional<StereoLevels> stereo;
};
