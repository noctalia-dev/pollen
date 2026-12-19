#include "render/core/damage_region.h"
#include "render/scene/custom_draw_node.h"
#include "render/scene/node.h"
#include "tests/test_check.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace {

  class UnsizedCustomNode final : public CustomDrawNode {
  public:
    void draw(RenderBackend&, const CustomDrawContext&) const override {}
  };

  class SizedCustomNode final : public CustomDrawNode {
  public:
    void draw(RenderBackend&, const CustomDrawContext&) const override {}
  };

  PaintSnapshotEntry makeEntry(
      std::uint64_t key, std::uint64_t version, BufferRect bounds, float opacity = 1.0F,
      Mat3 transform = Mat3::identity()
  ) {
    return PaintSnapshotEntry{
        .instanceKey = key,
        .paintVersion = version,
        .bufferBounds = bounds,
        .clipRect = BufferRect{.x = 0, .y = 0, .width = 1000, .height = 1000},
        .worldTransform = transform,
        .effectiveOpacity = opacity,
        .hasClip = false,
    };
  }

  void testDamageRegionClampingAndMerging() {
    DamageRegion region;
    // Out-of-bounds and empty rects are ignored.
    region.add(BufferRect{.x = -50, .y = -50, .width = 40, .height = 40}, 800, 600);
    region.add(BufferRect{.x = 800, .y = 0, .width = 20, .height = 20}, 800, 600);
    region.add(BufferRect{.x = 10, .y = 10, .width = 0, .height = 10}, 800, 600);
    TEST_CHECK(region.empty());

    // Partial out-of-bounds clamps to surface.
    region.add(BufferRect{.x = -10, .y = -5, .width = 30, .height = 25}, 800, 600);
    TEST_CHECK(region.rects().size() == 1);
    TEST_CHECK((region.rects()[0] == BufferRect{.x = 0, .y = 0, .width = 20, .height = 20}));

    // Adjacent rect merges with existing rect.
    region.add(BufferRect{.x = 20, .y = 0, .width = 15, .height = 20}, 800, 600);
    TEST_CHECK(region.rects().size() == 1);
    TEST_CHECK((region.rects()[0] == BufferRect{.x = 0, .y = 0, .width = 35, .height = 20}));

    // Disjoint rect stays separate.
    region.add(BufferRect{.x = 500, .y = 400, .width = 40, .height = 30}, 800, 600);
    TEST_CHECK(region.rects().size() == 2);

    // GL scissor Y-flip (bottom-left origin).
    const RenderScissor scissor = BufferRect{.x = 10, .y = 20, .width = 30, .height = 40}.toGlScissor(600);
    TEST_CHECK(scissor.x == 10);
    TEST_CHECK(scissor.y == 540);
    TEST_CHECK(scissor.width == 30);
    TEST_CHECK(scissor.height == 40);
  }

  void testDamageRegionCapAndDensityPromotion() {
    DamageRegion region;
    for (std::int32_t i = 0; i < 12; ++i) {
      region.add(BufferRect{.x = i * 40, .y = 0, .width = 10, .height = 10}, 1000, 1000);
    }
    TEST_CHECK(region.rects().size() <= DamageRegion::kMaxRects);
    // Pairwise disjoint invariant.
    for (std::size_t i = 0; i < region.rects().size(); ++i) {
      for (std::size_t j = i + 1; j < region.rects().size(); ++j) {
        TEST_CHECK(!region.rects()[i].intersects(region.rects()[j]));
      }
    }

    // Coverage >= 70% promotes to full surface.
    DamageRegion dense;
    dense.add(BufferRect{.x = 0, .y = 0, .width = 800, .height = 500}, 800, 600);
    dense.promoteToFullIfDense(800, 600);
    TEST_CHECK(dense.isFull(800, 600));
  }

  void testSnapshotDiff() {
    const std::vector<PaintSnapshotEntry> frame1 = {
        makeEntry(1, 1, BufferRect{.x = 10, .y = 10, .width = 50, .height = 20}),
        makeEntry(2, 1, BufferRect{.x = 200, .y = 200, .width = 60, .height = 30}),
    };

    // Identical snapshots yield empty damage.
    TEST_CHECK(diffPaintSnapshots(frame1, frame1, 1000, 1000).empty());

    // Inserting a new sibling damages only the new sibling, not unchanged ones.
    const std::vector<PaintSnapshotEntry> frame2 = {
        makeEntry(1, 1, BufferRect{.x = 10, .y = 10, .width = 50, .height = 20}),
        makeEntry(2, 1, BufferRect{.x = 200, .y = 200, .width = 60, .height = 30}),
        makeEntry(3, 1, BufferRect{.x = 500, .y = 500, .width = 40, .height = 40}),
    };
    const DamageRegion added = diffPaintSnapshots(frame1, frame2, 1000, 1000);
    TEST_CHECK(added.rects().size() == 1);
    TEST_CHECK((added.rects()[0] == BufferRect{.x = 500, .y = 500, .width = 40, .height = 40}));

    // Removing a node damages its old bounds.
    const DamageRegion removed = diffPaintSnapshots(frame2, frame1, 1000, 1000);
    TEST_CHECK(removed.rects().size() == 1);
    TEST_CHECK((removed.rects()[0] == BufferRect{.x = 500, .y = 500, .width = 40, .height = 40}));

    // Moving a node damages both old and new bounds.
    const std::vector<PaintSnapshotEntry> frameMoved = {
        makeEntry(1, 2, BufferRect{.x = 100, .y = 10, .width = 50, .height = 20}),
        makeEntry(2, 1, BufferRect{.x = 200, .y = 200, .width = 60, .height = 30}),
    };
    const DamageRegion moved = diffPaintSnapshots(frame1, frameMoved, 1000, 1000);
    TEST_CHECK(moved.rects().size() == 2);
    TEST_CHECK((moved.rects()[0] == BufferRect{.x = 10, .y = 10, .width = 50, .height = 20}));
    TEST_CHECK((moved.rects()[1] == BufferRect{.x = 100, .y = 10, .width = 50, .height = 20}));

    // Opacity change on existing node damages its bounds.
    const std::vector<PaintSnapshotEntry> frameOpacity = {
        makeEntry(1, 1, BufferRect{.x = 10, .y = 10, .width = 50, .height = 20}, 0.5F),
        makeEntry(2, 1, BufferRect{.x = 200, .y = 200, .width = 60, .height = 30}),
    };
    const DamageRegion faded = diffPaintSnapshots(frame1, frameOpacity, 1000, 1000);
    TEST_CHECK(faded.rects().size() == 1);
    TEST_CHECK((faded.rects()[0] == BufferRect{.x = 10, .y = 10, .width = 50, .height = 20}));
  }

  void testBufferAgeHistory() {
    TargetDamageState state;
    TEST_CHECK(state.needsFullDamage(1000, 1000, 1.0F, 1.0F, 1));

    DamageRegion d0;
    d0.setFull(1000, 1000);
    state.recordPresentedFrame(d0, {}, 1000, 1000, 1.0F, 1.0F, 1);
    TEST_CHECK(!state.needsFullDamage(1000, 1000, 1.0F, 1.0F, 1));
    TEST_CHECK(state.needsFullDamage(800, 1000, 1.0F, 1.0F, 1));

    DamageRegion d1;
    d1.add(BufferRect{.x = 10, .y = 10, .width = 20, .height = 20}, 1000, 1000);
    state.recordPresentedFrame(d1, {}, 1000, 1000, 1.0F, 1.0F, 1);

    DamageRegion d2;
    d2.add(BufferRect{.x = 200, .y = 200, .width = 30, .height = 30}, 1000, 1000);
    state.recordPresentedFrame(d2, {}, 1000, 1000, 1.0F, 1.0F, 1);

    DamageRegion current;
    current.add(BufferRect{.x = 500, .y = 500, .width = 25, .height = 25}, 1000, 1000);

    // age == 0 -> unknown back buffer -> full repaint.
    TEST_CHECK(state.computePaintDamage(current, 0, 1000, 1000).isFull(1000, 1000));

    // age == 1 -> current damage only.
    const DamageRegion age1 = state.computePaintDamage(current, 1, 1000, 1000);
    TEST_CHECK(age1.rects().size() == 1);
    TEST_CHECK((age1.rects()[0] == BufferRect{.x = 500, .y = 500, .width = 25, .height = 25}));

    // age == 2 -> current union d2.
    const DamageRegion age2 = state.computePaintDamage(current, 2, 1000, 1000);
    TEST_CHECK(age2.rects().size() == 2);

    // age == 3 -> current union d2 union d1.
    const DamageRegion age3 = state.computePaintDamage(current, 3, 1000, 1000);
    TEST_CHECK(age3.rects().size() == 3);

    // age > historyCount + 1 -> falls back to full repaint.
    TEST_CHECK(state.computePaintDamage(current, 10, 1000, 1000).isFull(1000, 1000));

    // invalidateAll resets history and forces full damage.
    state.invalidateAll();
    TEST_CHECK(state.needsFullDamage(1000, 1000, 1.0F, 1.0F, 1));
    TEST_CHECK(state.computePaintDamage(current, 1, 1000, 1000).isFull(1000, 1000));
  }

  void testNodeVersioningAndCustomBounds() {
    Node parent;
    auto* child = parent.addChild(std::make_unique<Node>());
    parent.clearDirty();

    const std::uint64_t parentVerBefore = parent.paintVersion();
    const std::uint64_t childVerBefore = child->paintVersion();

    child->markPaintDirty();
    TEST_CHECK(child->paintVersion() > childVerBefore);
    TEST_CHECK(parent.paintVersion() == parentVerBefore);
    TEST_CHECK(parent.paintDirty());

    // Transient layout geometry flips that restore the original position/size do not bump paintVersion.
    const std::uint64_t verBeforeLayoutFlip = child->paintVersion();
    child->setPosition(12.0F, 0.0F);
    child->setPosition(0.0F, 0.0F);
    child->setSize(90.0F, 36.0F);
    child->setSize(180.0F, 36.0F);
    TEST_CHECK(child->paintVersion() == verBeforeLayoutFlip);

    UnsizedCustomNode unsized;
    LayoutRect bounds{};
    TEST_CHECK(!unsized.paintBounds(bounds));

    SizedCustomNode sized;
    sized.setSize(48.0F, 24.0F);
    TEST_CHECK(sized.paintBounds(bounds));
    TEST_CHECK(bounds.x == 0.0F && bounds.y == 0.0F && bounds.width == 48.0F && bounds.height == 24.0F);
  }

} // namespace

int main() {
  testDamageRegionClampingAndMerging();
  testDamageRegionCapAndDensityPromotion();
  testSnapshotDiff();
  testBufferAgeHistory();
  testNodeVersioningAndCustomBounds();
  return 0;
}
