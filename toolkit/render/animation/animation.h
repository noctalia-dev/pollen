#pragma once

#include <chrono>
#include <cstdint>
#include <functional>

enum class Easing : std::uint8_t {
  Linear,
  EaseInQuad,
  EaseOutQuad,
  EaseInOutQuad,
  EaseOutCubic,
  EaseInOutCubic,
  EaseOutBack,
  CriticallyDampedSpring,
};

float applyEasing(Easing easing, float t);

struct Animation {
  using Clock = std::chrono::steady_clock;

  float startValue = 0.0F;
  float endValue = 0.0F;
  float durationMs = 0.0F;
  float initialVelocity = 0.0F; // Value per normalized duration.
  Clock::time_point startedAt;
  Easing easing = Easing::EaseOutQuad;
  std::function<void(float)> setter;
  std::function<void()> onComplete;
  bool finished = false;

  float advance(Clock::time_point now);
  bool retargetSpring(float target, Clock::time_point now);
};
