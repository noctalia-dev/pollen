#include "render/core/render_math.h"
#include "render/scene/node.h"
#include "test_check.h"

#include <cmath>

int main() {
  // A child halfway between two pixels keeps its place in the parent wherever the parent sits.
  for (const float scale : {1.0F, 1.25F, 1.5F, 1.75F, 2.0F}) {
    const float offset = 10.5F / scale;
    for (int parent = -40; parent <= 4000; ++parent) {
      const float origin = static_cast<float>(parent) / scale;
      const float gap = (snapToBufferPixel(origin + offset, scale) - origin) * scale;
      TEST_CHECK(std::lround(gap) == 11);
    }
  }

  // Wrappers inside a moving container keep their exact offsets, so nesting does not pull paint away from input.
  for (const float scale : {1.0F, 1.25F, 1.5F}) {
    Node container;
    container.setPixelAligned(true);
    const Node wrapper;
    for (int step = 0; step < 200; ++step) {
      const float origin = static_cast<float>(step) * 0.37F;
      const Mat3 aligned = Node::contentTransform(container, Mat3::translation(0.0F, origin), scale, scale);
      TEST_CHECK(std::abs(aligned.m[7] - origin) * scale < 0.51F);
      Mat3 nested = aligned;
      for (int depth = 0; depth < 4; ++depth) {
        nested = Node::contentTransform(wrapper, nested * Mat3::translation(0.0F, 0.4F / scale), scale, scale);
      }
      TEST_CHECK(std::abs((nested.m[7] - aligned.m[7]) * scale - 1.6F) < 0.01F);
    }
  }
  return 0;
}
