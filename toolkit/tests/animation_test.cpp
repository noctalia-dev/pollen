#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/animation/motion_service.h"
#include "tests/test_check.h"

#include <chrono>
#include <cmath>

namespace {
  using namespace std::chrono_literals;
  constexpr SpringSpec spring{900};

  void testPhysics() {
    SpringState single;
    TEST_CHECK(!SpringStep(spring, 0.1).advance(single, 1));
    TEST_NEAR(single.value, 1 - 4 * std::exp(-3.0), 1e-12);
    TEST_NEAR(single.velocity, 90 * std::exp(-3.0), 1e-12);

    SpringState split;
    const SpringStep step(spring, 0.01);
    for (int i = 0; i < 10; ++i) {
      step.advance(split, 1);
    }
    TEST_NEAR(split.value, single.value, 1e-12);
    TEST_NEAR(split.velocity, single.velocity, 1e-12);
    SpringState faster;
    SpringStep({2500}, 0.1).advance(faster, 1);
    TEST_CHECK(faster.value > single.value);

    for (const int direction : {1, -1}) {
      SpringState state;
      for (int i = 0; i < 100; ++i) {
        const double before = state.value;
        if (step.advance(state, direction)) {
          break;
        }
        TEST_CHECK(direction * (state.value - before) >= 0 && direction * state.value < 1);
      }
      TEST_CHECK(state.value == direction && state.velocity == 0);
    }

    // An impulse can move a spring even when it starts on the target.
    SpringState moving{1, 3};
    TEST_CHECK(!SpringStep(spring, 0).advance(moving, 1));
    TEST_CHECK(moving.value == 1 && moving.velocity == 3);
    TEST_CHECK(!step.advance(moving, 1) && moving.value > 1);
    TEST_CHECK(SpringStep(spring, 100).advance(moving, 1));
    TEST_CHECK(moving.value == 1 && moving.velocity == 0);
  }

  void testReversal() {
    const Animation::Clock::time_point start{};
    float value = 0;
    Animation animation{Animation::Spring{{}, 1, spring}, [&](float v) { value = v; }, {}, start};
    const auto& state = std::get<Animation::Spring>(animation.motion).state;
    const auto reverse = [&](auto when, float target) {
      animation.advance(when - 10us);
      const float before = value;
      TEST_CHECK(animation.retargetSpring(target, when));
      TEST_CHECK(value == before);
      animation.advance(when);
      const float at = value;
      animation.advance(when + 10us);
      TEST_NEAR(value - at, at - before, 0.000001F);
    };
    reverse(start + 35ms, 0);
    TEST_CHECK(state.velocity > 0);
    reverse(start + 80ms, 1);
    TEST_CHECK(state.velocity < 0);
    TEST_CHECK(animation.retargetSpring(1, start + 120ms));
    animation.advance(start + 1s);
    TEST_CHECK(value == 1 && state.velocity == 0);
    TEST_CHECK(animation.phase == Animation::Phase::Finished);
    TEST_CHECK(!animation.retargetSpring(0, start + 2s));
  }

  void testSpeed() {
    const auto sample = [](double speed, auto elapsed) {
      float value = 0;
      Animation animation{Animation::Spring{{}, 1, spring}, [&](float v) { value = v; }, {}, {}, speed};
      animation.advance(animation.sampledAt + elapsed);
      return value;
    };
    TEST_NEAR(sample(0.5, 200ms), sample(1, 100ms), 1e-6);
    TEST_NEAR(sample(2, 50ms), sample(1, 100ms), 1e-6);
  }

  void testRetargetLifecycle() {
    AnimationManager animations;
    float value = 0;
    int completions = 0;
    const auto id = animations.animateSpring({}, 1, spring, [&](float v) { value = v; }, [&] { ++completions; });
    TEST_CHECK(animations.retargetSpring(id, 0));
    TEST_CHECK(animations.retargetSpring(id, 1));
    TEST_CHECK(completions == 0);
    MotionService::instance().setEnabled(false);
    TEST_CHECK(value == 1);
    TEST_CHECK(animations.retargetSpring(id, 0));
    TEST_CHECK(value == 0);
    animations.tick(0);
    TEST_CHECK(completions == 1 && !animations.hasActive());
    TEST_CHECK(!animations.retargetSpring(id, 1));

    const auto timer = animations.animateTimer(0, 1, 60000, Easing::Linear, [&](float v) { value = v; });
    TEST_CHECK(!animations.retargetSpring(timer, 0));
    animations.tick(0);
    TEST_CHECK(value < 1 && animations.hasActive());
    animations.cancel(timer);
    MotionService::instance().setEnabled(true);
  }

  void testGroupCancellation() {
    AnimationManager animations;
    SpringState x{1, 10}, y{5, -2};
    int completions = 0;
    const auto group = animations.animateSprings(
        spring,
        [&](const SpringStep& step) {
          const bool done = step.advance(x, 2);
          return step.advance(y, 3) && done;
        },
        [&] {
          ++completions;
          animations.cancelForOwner(&y);
        },
        &x
    );
    TEST_CHECK(!animations.retargetSpring(group, 1));
    animations.animateSpring({}, 4, spring, {}, [&] { ++completions; }, &y);
    animations.reduceMotion();
    TEST_CHECK(x.value == 2 && y.value == 3 && x.velocity == 0 && y.velocity == 0);
    TEST_CHECK(completions == 0);
    animations.tick(0);
    TEST_CHECK(completions == 1 && !animations.hasActive());
  }
} // namespace

int main() {
  testPhysics();
  testReversal();
  testSpeed();
  testRetargetLifecycle();
  testGroupCancellation();
}
