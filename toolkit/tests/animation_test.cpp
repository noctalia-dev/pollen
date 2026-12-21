#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/animation/motion_service.h"
#include "tests/test_check.h"

#include <chrono>

namespace {
  constexpr auto spring = Easing::CriticallyDampedSpring;

  void testReversal() {
    using namespace std::chrono_literals;
    Animation animation{.endValue = 1.0F, .durationMs = 300.0F, .easing = spring};
    const auto start = animation.startedAt;

    // Sample both sides of each turn without relying on the frame rate.
    const auto reverse = [&](auto when, float target) {
      const float before = animation.advance(when - 10us);
      const float at = animation.advance(when);
      TEST_CHECK(animation.retargetSpring(target, when));
      TEST_CHECK(animation.advance(when) == at);
      const float after = animation.advance(when + 10us);
      TEST_NEAR(after - at, at - before, 0.000001F);
    };
    reverse(start + 35ms, 0.0F);
    TEST_CHECK(animation.initialVelocity > 0.0F);
    reverse(start + 80ms, 1.0F);
    TEST_CHECK(animation.initialVelocity < 0.0F);

    for (int i = 81; i < 380; ++i) {
      const float value = animation.advance(start + std::chrono::milliseconds(i));
      TEST_CHECK(value > 0.0F && value < 1.0F);
    }
    TEST_CHECK(animation.advance(start + 380ms) == 1.0F);
    TEST_CHECK(animation.finished);
    TEST_CHECK(!animation.retargetSpring(0.0F, start + 381ms));
  }

  void testRetargetLifecycle() {
    AnimationManager animations;
    float value = 0.0F;
    int completions = 0;
    const auto id = animations.animate(0.0F, 1.0F, 300.0F, spring, [&](float v) { value = v; }, [&] { ++completions; });
    TEST_CHECK(animations.retargetSpring(id, 0.0F));
    TEST_CHECK(animations.retargetSpring(id, 1.0F));
    TEST_CHECK(completions == 0);
    MotionService::instance().setEnabled(false);
    TEST_CHECK(value == 1.0F);
    TEST_CHECK(animations.retargetSpring(id, 0.0F));
    TEST_CHECK(value == 0.0F);
    animations.tick(0.0F);
    TEST_CHECK(completions == 1);
    TEST_CHECK(!animations.hasActive());
    TEST_CHECK(!animations.retargetSpring(id, 1.0F));
    MotionService::instance().setEnabled(true);

    const auto linear = animations.animate(0.0F, 1.0F, 300.0F, Easing::Linear, {});
    TEST_CHECK(!animations.retargetSpring(linear, 0.0F));
  }
} // namespace

int main() {
  TEST_CHECK(applyEasing(spring, 0.0F) == 0.0F);
  TEST_CHECK(applyEasing(spring, 1.0F) == 1.0F);

  // A spring used for layout must approach either target without overshooting.
  float previous = 0.0F;
  for (int i = 1; i <= 1000; ++i) {
    const float current = applyEasing(spring, static_cast<float>(i) / 1000.0F);
    TEST_CHECK(current >= previous && current <= 1.0F);
    previous = current;
  }
  TEST_NEAR(applyEasing(spring, 0.25F), 0.801F, 0.001F);
  TEST_NEAR(applyEasing(spring, 0.5F), 0.983F, 0.001F);
  testReversal();
  testRetargetLifecycle();
}
