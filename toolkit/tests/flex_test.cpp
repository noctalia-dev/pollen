#include "tests/test_check.h"
#include "tests/ui_test_renderer.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/slider_field.h"
#include "ui/controls/spacer.h"

namespace {
  void sliderReservesRoomForItsRange(Renderer& renderer) {
    auto field = ui::sliderField({
        .minValue = 80,
        .maxValue = 180,
        .step = 1,
        .value = 80,
        .unitsPerDisplayUnit = 10,
        .precision = 1,
        .suffix = "pt",
        .sliderWidth = Style::sliderDefaultWidth,
    });
    field->layout(renderer);
    auto& value = dynamic_cast<Input&>(*field->children().at(1));
    const float width = value.width();
    TEST_CHECK(width >= renderer.measureText("18.0", {.size = Style::fontSizeCaption}).width + 2 * Style::spaceXs);
    value.setValue("18.0");
    field->layout(renderer);
    TEST_NEAR(value.width(), width, 0.01F);
  }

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

  void scrollbarSitsInTheMargin(Renderer& renderer) {
    ScrollView* scroll = nullptr;
    auto host = ui::node({});
    host->setSize(200, 100);
    host->addChild(ui::scrollView({.out = &scroll, .viewportPaddingV = 0, .width = 200, .height = 100}));
    scroll->content()->addChild(ui::column({.height = 400}));
    const auto hitsBar = [&](float x) {
      for (const Node* node = Node::hitTest(host.get(), x, 50); node; node = node->parent()) {
        if (dynamic_cast<const Scrollbar*>(node)) {
          return true;
        }
      }
      return false;
    };
    const float bar = scroll->scrollbarGutter() - 1;
    for (const bool rtl : {false, true}) {
      Style::setRtl(rtl);
      scroll->setScrollbarInside(false);
      scroll->markLayoutDirty();
      scroll->layout(renderer);
      TEST_CHECK(scroll->scrollable());
      TEST_NEAR(scroll->content()->width(), 200, 0.01F);
      TEST_NEAR(scroll->contentViewportWidth(), 200, 0.01F);
      const float x = rtl ? -bar : 200 + bar;
      host->setClipChildren(false);
      TEST_CHECK(hitsBar(x));
      host->setClipChildren(true);
      TEST_CHECK(!hitsBar(x));
      host->setClipChildren(true, 0, 12);
      TEST_CHECK(!hitsBar(x));
      host->setClipChildren(true, 12);
      TEST_CHECK(hitsBar(x));
      // A hovered bar widens toward the content without taking its presses.
      auto* area = dynamic_cast<InputArea*>(Node::hitTest(host.get(), x, 50));
      TEST_CHECK(area != nullptr);
      area->dispatchEnter(0, 0);
      TEST_CHECK(hitsBar(x));
      TEST_CHECK(!hitsBar(rtl ? 1 : 199));
      area->dispatchLeave();

      scroll->setScrollbarInside(true);
      scroll->layout(renderer);
      TEST_NEAR(scroll->content()->width(), 200 - scroll->scrollbarGutter(), 0.01F);
      TEST_CHECK(!hitsBar(x));
      TEST_CHECK(hitsBar(rtl ? 1 : 199));
    }
    Style::setRtl(false);
  }

  void spacersAddNoGapOfTheirOwn(Renderer& renderer) {
    Flex* top = nullptr;
    Flex* bottom = nullptr;
    auto content = ui::column(
        {.gap = 8, .width = 50}, ui::spacer(), ui::column({.out = &top, .height = 20}), ui::spacer(), ui::spacer(),
        ui::column({.out = &bottom, .height = 20}), ui::spacer()
    );
    content->layout(renderer);
    TEST_NEAR(content->height(), 48, 0.01F);
    TEST_NEAR(top->y(), 0, 0.01F);
    TEST_NEAR(bottom->y(), 28, 0.01F);
    content->setSize(50, 88);
    content->layout(renderer);
    TEST_NEAR(top->y(), 10, 0.01F);
    TEST_NEAR(bottom->y(), 58, 0.01F);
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
  scrollbarSitsInTheMargin(renderer);
  spacersAddNoGapOfTheirOwn(renderer);
  sizedSpacerKeepsItsNaturalSize(renderer);
  UiTestRenderer largeText(2.0F);
  sliderReservesRoomForItsRange(largeText);
}
