#include "render/animation/animation.h"

#include <algorithm>
#include <cmath>

SpringStep::SpringStep(SpringSpec spec, double seconds)
    : m_seconds(seconds), m_frequency(std::sqrt(spec.stiffness)), m_decay(std::exp(-m_frequency * seconds)),
      m_stiffness(spec.stiffness), m_threshold(spec.stiffness * spec.epsilon * spec.epsilon) {}

bool SpringStep::advance(SpringState& state, double target) const {
  if (!snapping()) {
    const double x = state.value - target;
    const double drift = (state.velocity + m_frequency * x) * m_seconds;
    const double offset = (x + drift) * m_decay;
    const double velocity = (state.velocity - m_frequency * drift) * m_decay;
    // Remaining energy bounds future displacement, even when crossing the target at speed.
    if (m_stiffness * offset * offset + velocity * velocity > m_threshold) {
      state = {target + offset, velocity};
      return false;
    }
  }
  state = {target, 0};
  return true;
}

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
  }

  return t;
}

SpringStep Animation::step(SpringSpec spec, Clock::time_point now) {
  const auto previous = sampledAt;
  sampledAt = std::max(previous, now);
  return {spec, std::chrono::duration<double>(sampledAt - previous).count() * speed};
}

void Animation::advance(Clock::time_point now) {
  if (phase != Phase::Running) {
    phase = Phase::Finished;
    return;
  }
  if (auto* group = std::get_if<Group>(&motion)) {
    if (group->advance(step(group->spec, now))) {
      phase = Phase::Finished;
    }
    return;
  }

  float value;
  if (auto* spring = std::get_if<Spring>(&motion)) {
    if (step(spring->spec, now).advance(spring->state, spring->target)) {
      phase = Phase::Finished;
    }
    value = static_cast<float>(spring->state.value);
  } else {
    const auto& timed = std::get<Timed>(motion);
    const double elapsed = std::chrono::duration<double, std::milli>(now - sampledAt).count() * speed;
    if (elapsed >= timed.durationMs) {
      value = timed.to;
      phase = Phase::Finished;
    } else {
      value =
          std::lerp(timed.from, timed.to, applyEasing(timed.easing, static_cast<float>(elapsed / timed.durationMs)));
    }
  }
  if (setter) {
    setter(value);
  }
}

void Animation::snapToEnd() {
  phase = Phase::Snapped;
  if (auto* group = std::get_if<Group>(&motion)) {
    group->advance(SpringStep::snap());
  } else if (auto* spring = std::get_if<Spring>(&motion)) {
    spring->state = {spring->target, 0};
    if (setter) {
      setter(spring->target);
    }
  } else if (setter) {
    setter(std::get<Timed>(motion).to);
  }
}

bool Animation::retargetSpring(float target, Clock::time_point now) {
  auto* spring = std::get_if<Spring>(&motion);
  if (!spring || phase == Phase::Finished) {
    return false;
  }
  if (target != spring->target) {
    if (phase == Phase::Snapped) {
      spring->target = target;
      snapToEnd();
    } else {
      step(spring->spec, now).advance(spring->state, spring->target);
      spring->target = target;
    }
  }
  return true;
}
