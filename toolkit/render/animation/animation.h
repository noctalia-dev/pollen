#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <variant>

enum class Easing : std::uint8_t {
  Linear,
  EaseInQuad,
  EaseOutQuad,
  EaseInOutQuad,
  EaseOutCubic,
  EaseInOutCubic,
};

float applyEasing(Easing easing, float t);

struct SpringState {
  double value = 0;
  double velocity = 0; // Value units per second of motion.
};

struct SpringSpec {
  double stiffness = 900;
  double epsilon = 1e-4; // Remaining displacement in value units.
};

inline constexpr SpringSpec kLayoutSpring{900};
inline constexpr SpringSpec kControlSpring{2500};

// One exact, critically damped time step, reusable across a group of moving values.
class SpringStep {
public:
  SpringStep(SpringSpec spec, double seconds);
  static SpringStep snap() { return SpringStep{}; }
  bool snapping() const { return m_frequency == 0; }
  double seconds() const { return m_seconds; }
  // True once the value is exactly at rest.
  bool advance(SpringState& state, double target) const;

private:
  SpringStep() = default;
  double m_seconds = 0;
  double m_frequency = 0;
  double m_decay = 0;
  double m_stiffness = 0;
  double m_threshold = 0;
};

struct Animation {
  using Clock = std::chrono::steady_clock;

  struct Timed {
    float from;
    float to;
    float durationMs;
    Easing easing;
  };
  struct Spring {
    SpringState state;
    float target;
    SpringSpec spec;
  };
  struct Group {
    SpringSpec spec;
    std::function<bool(const SpringStep&)> advance;
  };
  // Snapped values are final, but their completion is still cancellable until the next tick.
  enum class Phase : std::uint8_t { Running, Snapped, Finished };

  std::variant<Timed, Spring, Group> motion;
  std::function<void(float)> setter;
  std::function<void()> onComplete;
  Clock::time_point sampledAt = Clock::now();
  double speed = 1;
  Phase phase = Phase::Running;

  void advance(Clock::time_point now);
  void snapToEnd();
  bool retargetSpring(float target, Clock::time_point now);

private:
  SpringStep step(SpringSpec spec, Clock::time_point now);
};
