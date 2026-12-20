#include "render/animation/animation.h"
#include "tests/test_check.h"

int main() {
  constexpr auto spring = Easing::CriticallyDampedSpring;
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
}
