#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/spacer.h"

namespace {
  void minimumsComeOutOfTheSharedSpace(Renderer& renderer) {
    Flex* large = nullptr;
    Flex* medium = nullptr;
    Flex* flexible = nullptr;
    auto row = ui::row(
        {.width = 300, .height = 20}, ui::column({.out = &medium, .minWidth = 90, .flexGrow = 1}),
        ui::column({.out = &large, .minWidth = 180, .flexGrow = 1}), ui::column({.out = &flexible, .flexGrow = 1})
    );
    // The medium minimum only exceeds its share once the large one has taken its space.
    row->layout(renderer);
    TEST_NEAR(large->width(), 180, 0.01F);
    TEST_NEAR(medium->width(), 90, 0.01F);
    TEST_NEAR(flexible->width(), 30, 0.01F);
    row->setSize(600, 20);
    row->layout(renderer);
    TEST_NEAR(large->width(), 200, 0.01F);
    TEST_NEAR(medium->width(), 200, 0.01F);
    TEST_NEAR(flexible->width(), 200, 0.01F);
    row->setSize(200, 20);
    row->layout(renderer);
    TEST_NEAR(large->width(), 180, 0.01F);
    TEST_NEAR(medium->width(), 90, 0.01F);
    TEST_NEAR(flexible->width(), 0, 0.01F);
  }

  void spacersDoNotGrowScrollingContent(Renderer& renderer) {
    Flex* card = nullptr;
    auto scroll = ui::scrollView({.viewportPaddingH = 0, .viewportPaddingV = 0});
    auto* content = scroll->content();
    content->setAlign(FlexAlign::Stretch);
    content->addChild(ui::column({.out = &card, .minHeight = 120, .flexGrow = 1}));
    auto* first = content->addChild(ui::spacer());
    content->addChild(ui::column({.height = 100}));
    auto* second = content->addChild(ui::spacer());
    const auto layout = [&](float height) {
      content->setMinHeight(height);
      for (int pass = 0; pass < 5; ++pass) {
        scroll->setSize(200, height);
        scroll->markLayoutDirty();
        scroll->layout(renderer);
      }
    };
    layout(150);
    TEST_NEAR(first->height(), 0, 0.01F);
    TEST_NEAR(content->height(), 220, 0.01F);
    layout(400);
    TEST_NEAR(card->height(), 120, 0.01F);
    TEST_NEAR(first->height(), 90, 0.01F);
    TEST_NEAR(second->height(), 90, 0.01F);
    layout(150);
    TEST_NEAR(first->height(), 0, 0.01F);
    TEST_NEAR(content->height(), 220, 0.01F);
  }

  void sizedSpacerKeepsItsNaturalSize(Renderer& renderer) {
    auto spacer = ui::spacer();
    auto* gap = spacer.get();
    gap->setSize(20, 0);
    auto row = ui::row({.width = 100, .height = 10}, std::move(spacer));
    row->layout(renderer);
    TEST_NEAR(gap->width(), 100, 0.01F);
    TEST_NEAR(gap->measure(renderer, {}).width, 20, 0.01F);
  }
} // namespace

int main() {
  UiTestRenderer renderer;
  minimumsComeOutOfTheSharedSpace(renderer);
  spacersDoNotGrowScrollingContent(renderer);
  sizedSpacerKeepsItsNaturalSize(renderer);
}
