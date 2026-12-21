#include "render/animation/animation.h"

#include <algorithm>
#include <cmath>

namespace {
  struct SpringSample {
    float value;
    float velocity;
  };

  SpringSample spring(float from, float to, float initialVelocity, float t) {
    if (t >= 1.0F) {
      return {to, 0.0F};
    }
    // Closed-form critically damped response and its derivative in normalized time.
    // After 12 time constants the remaining displacement from rest is below 0.01%.
    constexpr double rate = 12.0;
    const double x = rate * t;
    const double decay = std::exp(-x);
    const double distance = (to - from) / (1.0 - (1.0 + rate) * std::exp(-rate));
    return {
        static_cast<float>(from + distance * (1.0 - (1.0 + x) * decay) + initialVelocity * t * decay),
        static_cast<float>((distance * rate * x + initialVelocity * (1.0 - x)) * decay),
    };
  }

  float progress(const Animation& animation, Animation::Clock::time_point now) {
    const float elapsed = std::chrono::duration<float, std::milli>(now - animation.startedAt).count();
    return animation.durationMs > 0.0F ? std::clamp(elapsed / animation.durationMs, 0.0F, 1.0F) : 1.0F;
  }
} // namespace

float applyEasing(Easing easing, float t) {
  t = std::clamp(t, 0.0F, 1.0F);

  switch (easing) {
  case Easing::Linear:
    return t;

  case Easing::EaseInQuad:
    return t * t;

  case Easing::EaseOutQuad:
    return t * (2.0F - t);

  case Easing::EaseInOutQuad:
    if (t < 0.5F) {
      return 2.0F * t * t;
    }
    return -1.0F + (4.0F - 2.0F * t) * t;

  case Easing::EaseOutCubic: {
    const float f = t - 1.0F;
    return f * f * f + 1.0F;
  }

  case Easing::EaseInOutCubic: {
    if (t < 0.5F) {
      return 4.0F * t * t * t;
    }

    const float f = 2.0F * t - 2.0F;
    return 0.5F * f * f * f + 1.0F;
  }

  case Easing::EaseOutBack: {
    constexpr float c1 = 1.70158F;
    constexpr float c3 = c1 + 1.0F;
    const float f = t - 1.0F;
    return 1.0F + c3 * f * f * f + c1 * f * f;
  }

  case Easing::CriticallyDampedSpring:
    return spring(0.0F, 1.0F, 0.0F, t).value;
  }

  return t;
}

float Animation::advance(Clock::time_point now) {
  const float t = progress(*this, now);
  finished = t >= 1.0F;
  if (easing == Easing::CriticallyDampedSpring) {
    return spring(startValue, endValue, initialVelocity, t).value;
  }
  return startValue + (endValue - startValue) * applyEasing(easing, t);
}

bool Animation::retargetSpring(float target, Clock::time_point now) {
  if (finished || easing != Easing::CriticallyDampedSpring) {
    return false;
  }
  if (target != endValue) {
    const auto current = spring(startValue, endValue, initialVelocity, progress(*this, now));
    startValue = current.value;
    initialVelocity = current.velocity;
    endValue = target;
    startedAt = now;
  }
  return true;
}
