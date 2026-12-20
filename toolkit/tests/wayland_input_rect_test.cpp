#include "tests/test_check.h"
#include "wayland/surface.h"

int main() {
  // Fractional regions must meet at the same edge even when a reveal crosses the surface origin.
  const auto left = InputRect::fromLayout({-1.25F, 2.5F, 80.5F, 20.25F});
  const auto right = InputRect::fromLayout({79.25F, 2.5F, 80.5F, 20.25F});
  TEST_CHECK((left == InputRect{-1, 3, 80, 20}));
  TEST_CHECK(left.x + left.width == right.x);
  TEST_CHECK(right.x + right.width == 160);
  TEST_CHECK(InputRect::fromLayout({0.5F, 0.5F, 0, 0}).height == 0);
}
