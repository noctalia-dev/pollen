// Covers the click-vs-drag split for adapter-consumed presses. Pointers emit
// motion between press and release (and a scene-root swap replays enter as
// motion), so a grid that forwards every motion as a drag turns each click on a
// reorderable item into a zero-distance drag the adapter can never tell apart
// from a real one.

#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "tests/test_check.h"
#include "ui/controls/box.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/item_state.h"
#include "ui/style.h"

#include <array>
#include <cstddef>
#include <linux/input-event-codes.h>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  class StubRenderer final : public Renderer {
  public:
    TextMetrics measureText(
        std::string_view, float fontSize, const TextFont&, float, int, TextAlign, TextEllipsize, bool
    ) override {
      return TextMetrics{.bottom = fontSize};
    }

    TextMetrics measureFont(float fontSize, const TextFont&) override { return TextMetrics{.bottom = fontSize}; }

    void measureTextCursorStops(
        std::string_view, float, const std::vector<std::size_t>&, std::vector<float>&, const TextFont&
    ) override {}

    void measureTextCursorStopsWrapped(
        std::string_view, float, const std::vector<std::size_t>&, float, std::vector<TextCursorStop>&, const TextFont&
    ) override {}

    TextMetrics measureGlyph(char32_t, float) override { return TextMetrics{}; }

    TextureManager& textureManager() override { std::abort(); }
    float renderScale() const noexcept override { return 1.0F; }
  };

  // Stands in for the launcher's pinned-entry adapters: consumes the press so it
  // can tell a reorder drag from an activation on release.
  class RecordingAdapter final : public VirtualGridAdapter {
  public:
    std::size_t itemCount() const override { return tiles.size(); }
    [[nodiscard]] std::unique_ptr<Node> createTile() override { return std::make_unique<Box>(); }
    void bindTile(Node& node, std::size_t index, ItemState state) override {
      auto& tile = static_cast<Box&>(node);
      tiles.at(index) = &tile;
      state.dropTarget = dropIndex == index;
      applyItemState(tile, state);
    }

    bool onPointerPress(std::size_t index, float, float, float, float) override {
      presses.push_back(index);
      clickIndex = index;
      return true;
    }

    bool onPointerDrag(std::optional<std::size_t> index, float, float, float, float) override {
      drags.push_back(index);
      clickIndex.reset();
      return std::exchange(dropIndex, index) != index;
    }

    PointerReleaseResult onPointerRelease(std::optional<std::size_t> index) override {
      releases.push_back(index);
      return {
          .rebind = std::exchange(dropIndex, std::nullopt).has_value(),
          .activateIndex = std::exchange(clickIndex, std::nullopt),
      };
    }

    void onPointerCancel() override {
      clickIndex.reset();
      dropIndex.reset();
    }

    void onActivate(std::size_t index) override { activations.push_back(index); }

    void reset() {
      presses.clear();
      drags.clear();
      releases.clear();
      activations.clear();
    }

    std::array<Box*, 4> tiles{};
    std::optional<std::size_t> clickIndex, dropIndex;
    std::vector<std::size_t> activations;
    std::vector<std::size_t> presses;
    std::vector<std::optional<std::size_t>> drags;
    std::vector<std::optional<std::size_t>> releases;
  };

  constexpr float kCellHeight = 40.0F;

} // namespace

int main() {
  StubRenderer renderer;
  RecordingAdapter adapter;
  Palette colors{};
  colors.onSurface = rgbHex(0xFFFFFF);
  colors.secondary = rgbHex(0x88AABB);
  setPalette(colors);

  VirtualGridView grid;
  grid.setAdapter(&adapter);
  grid.setColumns(1);
  grid.setSquareCells(false);
  grid.setCellHeight(kCellHeight);
  grid.setRowGap(0.0F);
  grid.setSize(100.0F, 200.0F);
  grid.layout(renderer);

  InputArea* area = grid.focusArea();
  TEST_CHECK(area != nullptr);

  const float threshold = Style::dragStartThreshold;

  {
    // A click that jitters below the threshold is a click, not a drag.
    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    grid.layout(renderer);
    TEST_NEAR(adapter.tiles[0]->style().fill.a, 0.16F, 0.001F);
    area->dispatchMotion(10.0F + threshold - 0.5F, 10.0F);
    area->dispatchPress(10.0F + threshold - 0.5F, 10.0F, BTN_LEFT, false);
    grid.layout(renderer);
    TEST_NEAR(adapter.tiles[0]->style().fill.a, 0.10F, 0.001F);
    TEST_CHECK(adapter.presses == std::vector<std::size_t>{0});
    TEST_CHECK(adapter.drags.empty());
    TEST_CHECK(adapter.releases == std::vector<std::optional<std::size_t>>{std::optional<std::size_t>{0}});
  }

  {
    // The motion replayed after a scene-root swap carries the press position.
    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    area->dispatchMotion(10.0F, 10.0F);
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, false);
    TEST_CHECK(adapter.drags.empty());
    TEST_CHECK(adapter.releases.size() == 1);
  }

  {
    // Past the threshold the adapter gets the drag, with the item under the
    // pointer, and no drag event for the travel that was still below it.
    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    area->dispatchMotion(10.0F, 10.0F + threshold - 0.5F);
    area->dispatchMotion(10.0F, 10.0F + threshold + 1.0F);
    area->dispatchMotion(10.0F, kCellHeight + 10.0F);
    area->dispatchPress(10.0F, kCellHeight + 10.0F, BTN_LEFT, false);
    TEST_CHECK(
        adapter.drags
        == std::vector<std::optional<std::size_t>>{
            std::optional<std::size_t>{0},
            std::optional<std::size_t>{1},
        }
    );
    TEST_CHECK(adapter.releases == std::vector<std::optional<std::size_t>>{std::optional<std::size_t>{1}});
  }

  {
    // Once armed, the gesture stays a drag even if the pointer returns inside
    // the threshold radius.
    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    area->dispatchMotion(10.0F, 10.0F + threshold + 1.0F);
    area->dispatchMotion(10.0F, 10.0F);
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, false);
    TEST_CHECK(
        adapter.drags
        == std::vector<std::optional<std::size_t>>{
            std::optional<std::size_t>{0},
            std::optional<std::size_t>{0},
        }
    );
  }

  {
    // The threshold is a logical distance: it scales with the surface.
    adapter.reset();
    grid.setScale(2.0F);
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    grid.layout(renderer);
    TEST_NEAR(adapter.tiles[0]->style().fill.a, 0.16F, 0.001F);
    area->dispatchMotion(10.0F + threshold + 1.0F, 10.0F);
    TEST_CHECK(adapter.drags.empty());
    area->dispatchMotion(10.0F + 2.0F * threshold + 1.0F, 10.0F);
    TEST_CHECK(adapter.drags.size() == 1);
    area->dispatchPress(10.0F + 2.0F * threshold + 1.0F, 10.0F, BTN_LEFT, false);
    grid.setScale(1.0F);
  }

  {
    // A fresh press re-arms: the anchor is the press point, not wherever the
    // previous gesture ended.
    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    area->dispatchMotion(10.0F, 10.0F + threshold + 1.0F);
    area->dispatchPress(10.0F, 10.0F + threshold + 1.0F, BTN_LEFT, false);
    TEST_CHECK(adapter.drags.size() == 1);

    adapter.reset();
    area->dispatchPress(10.0F, 10.0F, BTN_LEFT, true);
    area->dispatchMotion(10.0F, 10.0F + threshold - 0.5F);
    area->dispatchPress(10.0F, 10.0F + threshold - 0.5F, BTN_LEFT, false);
    TEST_CHECK(adapter.drags.empty());
    TEST_CHECK(adapter.releases.size() == 1);
  }

  {
    // Cancelling while the pointer stays put must erase the drop ring without activating either item.
    adapter.reset();
    area->dispatchPress(10, 10, BTN_LEFT, true);
    area->dispatchMotion(10, kCellHeight + 10);
    grid.layout(renderer);
    TEST_CHECK(adapter.tiles[1]->style().borderWidth == Style::focusRingWidth);
    area->dispatchCancel();
    grid.layout(renderer);
    TEST_CHECK(adapter.tiles[1]->style().borderWidth == 0);
    area->dispatchPress(10, kCellHeight + 10, BTN_LEFT, false);
    TEST_CHECK(adapter.releases.empty() && adapter.activations.empty());

    area->dispatchPress(10, kCellHeight + 10, BTN_LEFT, true);
    area->dispatchPress(10, kCellHeight + 10, BTN_LEFT, false);
    TEST_CHECK(adapter.activations == std::vector<std::size_t>{1});
  }

  return 0;
}
