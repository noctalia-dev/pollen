#include "config/config_types.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/widgets/dock/pin_drag.h"
#include "shell/wayland/capture_scale.h"
#include "shell/wayland/minimize_target.h"
#include "test_check.h"
#include "ui/builders.h"

#include <array>

int main() {
  using namespace shell::dock;
  using pollen::desktop::ipc::dock::Appearance;
  using pollen::desktop::ipc::dock::PreviewSize;
  using window_capture::scaleFor;
  {
    auto bar = ui::node({.width = 300, .height = 100});
    auto* viewport = bar->addChild(ui::node({.x = 40, .y = 20, .width = 60, .height = 40, .clipChildren = true}));
    auto* icon = viewport->addChild(ui::node({.x = 10, .y = 10, .width = 20, .height = 20}));
    icon->setScale(2);
    TEST_CHECK((visibleIconBounds(*icon) == InputRect{40, 20, 40, 40}));
    icon->setTranslate(45, 0);
    TEST_CHECK((visibleIconBounds(*icon) == InputRect{85, 20, 15, 40}));
    icon->setTranslate(65, 0);
    TEST_CHECK(visibleIconBounds(*icon) == InputRect{});
    icon->setTranslate(0, 0);
    viewport->setVisible(false);
    TEST_CHECK(visibleIconBounds(*icon) == InputRect{});
    viewport->setVisible(true);
    viewport->setOpacity(0);
    TEST_CHECK(visibleIconBounds(*icon) == InputRect{});
  }
  {
    const ToplevelIdentity window{"foot", "Terminal", false, false};
    const ToplevelIdentity minimized{"foot", "Terminal", false, true};
    const InputRect first{10, 4, 32, 32};
    const InputRect second{50, 4, 32, 32};
    MinimizeTargets grouped;
    grouped.add("a", window, first);
    grouped.add("a", window, second); // The pin duplicates the running icon.
    grouped.countHandle(window);
    TEST_CHECK(grouped.iconFor(window) == first);
    grouped.countHandle(window);
    TEST_CHECK(grouped.iconFor(window) == InputRect{}); // One icon is filtered out.
    grouped.add("b", window, first);
    TEST_CHECK(grouped.iconFor(window) == first);

    MinimizeTargets split;
    split.add("a", window, first);
    split.add("b", window, second);
    split.add("c", minimized, second);
    split.countHandle(window);
    split.countHandle(window);
    split.countHandle(minimized);
    TEST_CHECK(split.iconFor(window) == InputRect{});
    TEST_CHECK(split.iconFor(minimized) == second);
  }

  TEST_CHECK(scaleFor(1920, 1080, {178, 100}) == 95);
  TEST_CHECK(scaleFor(1080, 1920, {240, 135}) == 72);
  TEST_CHECK(scaleFor(1920, 1080, {242, 136}) == 128);
  TEST_CHECK(scaleFor(900, 500, {324, 180}) == 185);
  TEST_CHECK(scaleFor(651, 362, {324, 180}, 185) == 185);
  // The same window moves to a 2x display, then returns. Constraints
  // already include the previous factor. Rescaling must settle both ways.
  TEST_CHECK(scaleFor(1920, 1080, {178, 100}, 128) == 48);
  TEST_CHECK(scaleFor(720, 405, {178, 100}, 48) == 48);
  TEST_CHECK(scaleFor(360, 203, {178, 100}, 48) == 95);
  TEST_CHECK(scaleFor(713, 401, {178, 100}, 95) == 95);
  TEST_CHECK(scaleFor(48, 36, {240, 135}) == window_capture::native);
  TEST_CHECK(scaleFor(8192, 4096, {1, 1}) == 1);
  const auto row = previewGrid(4, 1920, 900, 1.75F, PreviewSize::Medium);
  TEST_CHECK(row.columns == 4 && row.contentHeight == row.cardHeight);
  const auto grid = previewGrid(4, row.width - 1, 900, 1.75F, PreviewSize::Medium);
  TEST_CHECK(grid.columns == 2 && grid.height > row.height && grid.width < row.width);
  const auto wideGrid = previewGrid(7, 2560, 1440, 1.8F, PreviewSize::Large);
  TEST_CHECK(wideGrid.columns == 4 && wideGrid.contentHeight < wideGrid.height);
  TEST_CHECK(wideGrid.position(4).x * 2 == wideGrid.position(1).x && wideGrid.position(4).y > 0);
  const auto left = previewGrid(7, 2560, 1440, 1.8F, PreviewSize::Large, PreviewFlow::ColumnsFromLeft);
  const auto right = previewGrid(7, 2560, 1440, 1.8F, PreviewSize::Large, PreviewFlow::ColumnsFromRight);
  TEST_CHECK(left.columns == 2 && left.contentHeight < left.height && left.width < wideGrid.width);
  TEST_CHECK(left.position(3).x == 0 && left.position(3).y + left.cardHeight == left.contentHeight);
  TEST_CHECK(left.position(4).x > 0 && left.position(4).y * 2 == left.position(1).y);
  TEST_CHECK(left.position(6).y + left.cardHeight + left.position(4).y == left.contentHeight);
  for (std::size_t i = 0; i < left.count; ++i) {
    TEST_CHECK(left.position(i).x + right.position(i).x == left.position(4).x);
    TEST_CHECK(left.position(i).y == right.position(i).y);
  }
  const auto column = previewGrid(4, 1280, 800, 1.8F, PreviewSize::Medium, PreviewFlow::ColumnsFromRight);
  TEST_CHECK(column.columns == 1 && column.position(3).y + column.cardHeight == column.contentHeight);
  const auto shortGrid = previewGrid(7, 1200, 780, 1.8F, PreviewSize::Large, PreviewFlow::ColumnsFromLeft);
  TEST_CHECK(shortGrid.columns == 3 && shortGrid.contentHeight < shortGrid.height);
  TEST_CHECK(shortGrid.position(3).y == shortGrid.position(5).y && shortGrid.position(3).x < shortGrid.position(5).x);
  const auto overflow = previewGrid(7, 720, 600, 1.8F, PreviewSize::Large, PreviewFlow::ColumnsFromRight);
  TEST_CHECK(overflow.columns == 2 && overflow.contentHeight > overflow.height && overflow.width <= 720);
  const auto balanced = previewGrid(5, 2560, 1440, 1.8F, PreviewSize::Medium);
  TEST_CHECK(balanced.columns == 3 && balanced.height == grid.height);
  const auto shortDisplay = previewGrid(10, 1920, 400, 1.75F, PreviewSize::Medium);
  TEST_CHECK(shortDisplay.columns == 5 && shortDisplay.contentHeight < shortDisplay.height);
  const auto narrow = previewGrid(10, 180, 400, 1.75F, PreviewSize::Large);
  TEST_CHECK(narrow.width <= 180 && narrow.columns == 1 && narrow.contentHeight > narrow.height);
  TEST_CHECK(previewGrid(6, 1920, 900, 1.75F, PreviewSize::Small).cardHeight < row.cardHeight);
  TEST_CHECK(previewGrid(6, 1920, 900, 1.75F, PreviewSize::Large).cardHeight > row.cardHeight);
  TEST_CHECK(previewGrid(1, 900, 600, .5F, PreviewSize::Medium).cardWidth < row.cardWidth);
  TEST_CHECK(previewGrid(0, 900, 600, 1.F, PreviewSize::Medium).columns == 0);

  DockWidgetOptions options;
  WidgetBackgroundSpec background{.enabled = true};
  const auto slim = metrics(options, 34, 1, .76F, {});
  TEST_CHECK(!slim.magnified && slim.icon == 16 && slim.outset == 0 && slim.cross == 26);
  TEST_CHECK(metrics(options, 34, 1, .76F, background) == slim);
  TEST_CHECK(!metrics(options, 47, 2, .76F, {}).magnified);
  TEST_CHECK(metrics(options, 48, 1, .76F, {}).magnified);
  TEST_CHECK(metrics(options, 64, 1, .75F, background).magnified);
  background.border = colorSpecFromRole(ColorRole::Primary);
  background.borderWidth = 1;
  TEST_CHECK(!metrics(options, 64, 1, .75F, background).magnified);
  TEST_CHECK(metrics(options, 34, 1, .76F, background).cross == 24);
  background.enabled = false;
  TEST_CHECK(metrics(options, 34, 1, .76F, background) == slim);
  const auto large = metrics(options, 64, 2, .76F, {});
  TEST_CHECK(large.magnified && large.icon == 48 && static_cast<float>(large.outset) >= large.icon * .45F);
  // The built-in bottom bar must magnify in Auto, including with workspace groups.
  TEST_CHECK(metrics(options, 56, 1.75F, .76F, {}).magnified);
  options.groupByWorkspace = true;
  TEST_CHECK(metrics(options, 56, 1.75F, .76F, {}).magnified);
  const auto grouped = metrics(options, 34, 1, .76F, {});
  TEST_CHECK(grouped.cross == 25 && grouped.icon == 16);
  TEST_CHECK(metrics(options, 34, 1, .76F, {.enabled = true}).cross == 22);
  TEST_CHECK(metrics(options, 24, 1, .1F, {}).icon > 0);
  // Activity marks fit between the icon and the border of an active group.
  for (const auto& size :
       {metrics(options, 24, 1, .76F, {}), grouped, metrics(options, 34, 1.25F, .76F, {}),
        metrics(options, 56, 1.75F, .76F, {})}) {
    const auto dot = mark(size, true);
    TEST_CHECK(dot.inset >= kActiveGroupBorder && dot.inset + dot.thickness <= (size.cross - size.icon) * .5F);
  }
  options.workspaceGroupCapsule = false;
  TEST_CHECK(metrics(options, 34, 1, .76F, {}) == grouped);
  // Raising the scale never shrinks icons, and uses the margin when nothing is painted.
  for (const bool byWorkspace : {false, true}) {
    options.groupByWorkspace = byWorkspace;
    for (const bool painted : {false, true}) {
      float previous = 0;
      for (const float scale : {.5F, .75F, 1.F, 1.25F, 1.5F, 2.F, 2.5F}) {
        const auto size = metrics(options, 34, scale, .76F, {.enabled = painted});
        TEST_CHECK(size.icon >= previous && size.icon < size.cross && size.cross <= 34);
        previous = size.icon;
      }
    }
    TEST_CHECK(metrics(options, 34, 1.25F, .76F, {}).icon == 20);
  }
  options.groupByWorkspace = false;
  TEST_CHECK(metrics(options, 34, 1.5F, .76F, {}).icon == 24);
  options.appearance = Appearance::Compact;
  TEST_CHECK(metrics(options, 56, 2, .76F, {}).cross == 43);
  options.appearance = Appearance::Magnified;
  const auto forced = metrics(options, 34, 1, .76F, {});
  TEST_CHECK(forced.magnified && forced.cross == 34);

  using Placement = pollen::desktop::ipc::dock::WorkspaceLabelPlacement;
  const auto corner = headerLayout(Placement::Corner, true, 10, 8, 22, 2);
  const auto centeredBadge = headerLayout(Placement::Centered, true, 10, 8, 22, 2);
  TEST_CHECK(corner.overhang == 2 && corner.cross == 0 && corner.length == 12);
  TEST_CHECK(centeredBadge.overhang == 4 && centeredBadge.cross == 7 && centeredBadge.length == 12);
  const auto inside = headerLayout(Placement::Inside, true, 10, 8, 22, 2);
  TEST_CHECK(inside.overhang == 0 && inside.main == 4 && inside.cross == 7);
  const auto verticalBadge = headerLayout(Placement::Centered, true, 8, 10, 22, 2);
  TEST_CHECK(verticalBadge.cross == 6 && verticalBadge.length == 10);
  TEST_CHECK(headerLayout(Placement::Corner, false, 0, 0, 22, 2).length == 0);
  const auto text = headerLayout(Placement::Centered, false, 48, 8, 22, 2);
  TEST_CHECK(text.overhang > text.main + 48 && text.length >= text.overhang);
  const auto name = headerLayout(Placement::Corner, true, 48, 8, 22, 2);
  TEST_CHECK(name.main >= 0 && name.length > name.main + 48);

  std::array<LensItem, 3> run{{{30}, {90}, {150}}};
  const SpringStep frame{kControlSpring, .02};
  const SpringStep settle{kControlSpring, 1};
  TEST_CHECK(animateRun(run, large, 90, 1.45F, frame));
  const double partial = run[1].zoom.value;
  TEST_CHECK(partial > 1 && partial < 1.45 && run[1].zoom.velocity > 0);
  TEST_CHECK(animateRun(run, large, std::nullopt, 1.45F, SpringStep{kControlSpring, .001}));
  TEST_CHECK(run[1].zoom.value > partial);
  TEST_CHECK(animateRun(run, large, std::nullopt, 1.45F, frame));
  TEST_CHECK(run[1].zoom.velocity < 0);
  TEST_CHECK(!animateRun(run, large, 90, 1.45F, settle));
  TEST_NEAR(run[1].zoom.value, 1.45F, .001F);
  TEST_NEAR(run[0].shift, -run[2].shift, .001F);
  TEST_CHECK(run[0].shift < 0 && run[0].zoom.value < run[1].zoom.value);
  TEST_CHECK(animateRun(run, large, 30, 1.45F, frame));
  TEST_CHECK(!animateRun(run, large, std::nullopt, 1.45F, SpringStep::snap()));
  for (const auto& item : run) {
    TEST_CHECK(item.zoom.value == 1 && item.zoom.velocity == 0 && item.shift == 0);
  }
  // Wherever the pointer is, icons stay within pad of the run's ends.
  options.magnificationScale = 2;
  const auto strong = metrics(options, 56, 1.75F, .76F, {});
  std::array<LensItem, 2> pair{{{strong.pitch * .5F}, {strong.pitch * 1.5F}}};
  for (float at = 0; at <= 2 * strong.pitch; at += 4) {
    TEST_CHECK(!animateRun(pair, strong, at, 2, settle));
    for (const auto& item : pair) {
      const float extent = strong.icon * static_cast<float>(item.zoom.value) * .5F;
      TEST_CHECK(item.center + item.shift - extent >= -strong.pad - .01F);
      TEST_CHECK(item.center + item.shift + extent <= 2 * strong.pitch + strong.pad + .01F);
    }
  }
  const SpanState before{40, 40, 1};
  const SpanState after{80, 40, 1};
  const auto neighbor = interpolateSpan(before, after, .5F);
  TEST_CHECK(neighbor.start == 60 && neighbor.opacity == 1);
  TEST_CHECK(interpolateSpan(after, before, .5F).start == 60);
  TEST_CHECK(interpolateSpan(after, before, 1).start == 40);
  TEST_CHECK(interpolateSpan(std::nullopt, before, .5F).opacity == 0);
  TEST_NEAR(interpolateSpan(std::nullopt, before, .75F).opacity, .5F, .001F);

  const SpanState small{0, 60, 1};
  const SpanState wide{0, 100, 1};
  const auto growing = interpolateSpan(small, wide, .5F);
  const auto following = interpolateSpan(SpanState{60, 60, 1}, {100, 60, 1}, .5F);
  TEST_CHECK(growing.length == 80 && growing.length == following.start);
  TEST_CHECK(interpolateSpan(growing, small, .5F).length == 70);
  TEST_CHECK(interpolateSpan(following, {60, 60, 1}, .5F).start == 70);
  TEST_CHECK(interpolateSpan(growing, small, 1).length == 60);
  TEST_CHECK(interpolateSpan(std::nullopt, wide, 1).opacity == 1);
  TEST_CHECK(interpolateSpan(small, {0, 0, 0}, 1).length == 0);
  TEST_NEAR(interpolateSpan(small, {0, 60, 0}, .5F).opacity, .5F, .001F);
  TEST_CHECK(interpolateSpan(small, {0, 60, 0}, 1).opacity == 0);

  TEST_CHECK(viewport(500, 75, 60).collapsed);
  auto clipped = viewport(500, 160, 60);
  TEST_CHECK(!clipped.collapsed && clipped.width + clipped.button * 2 == 160 && clipped.limit + clipped.width == 500);

  PinDrag drag;
  drag.press(0, 30);
  drag.move(31, 1, run);
  TEST_CHECK(!drag.dragging() && !drag.suppressClick());
  drag.move(500, 1, run);
  TEST_CHECK(drag.dragging() && drag.target == 2 && drag.shift(0, run) == 120 && drag.shift(1, run) == -60);
  drag.finish(true);
  TEST_CHECK(!drag.dragging() && drag.suppressClick() && drag.shift(2, run) == -60);
  drag.cancel();
  TEST_CHECK(drag.shift(0, run) == 0 && !drag.owns(0));

  BarConfig bar;
  bar.thickness = 64;
  bar.marginEnds = LengthSpec::fromPixels(12);
  bar.concaveEdgeCorners = true;
  for (const auto* edge : {"left", "right", "top", "bottom"}) {
    bar.position = edge;
    const bool vertical = bar.position == "left" || bar.position == "right";
    bar.fitContent = false;
    const auto full = computeBarSurfaceSpec(bar, large.outset);
    TEST_CHECK((vertical ? full.marginTop : full.marginLeft) == 12);
    TEST_CHECK((vertical ? full.marginBottom : full.marginRight) == 12);
    bar.fitContent = true;
    const auto spec = computeBarSurfaceSpec(bar, large.outset);
    TEST_CHECK(spec.exclusiveZone == computeBarSurfaceSpec(bar).exclusiveZone);
    const int extent = static_cast<int>(vertical ? spec.surfaceWidth : spec.surfaceHeight);
    TEST_CHECK(extent == 64 + large.outset);
    const auto available = barBodyRect(bar, vertical ? extent : 800, vertical ? 800 : extent);
    TEST_CHECK((vertical ? available.y : available.x) == 0);
    TEST_CHECK((vertical ? available.height : available.width) == 800);
    const auto body = fittedBarBody(available, vertical, 200);
    TEST_CHECK((vertical ? body.y : body.x) == 300);
    TEST_CHECK(
        (vertical ? body.x : body.y) == ((bar.position == "right" || bar.position == "bottom") ? large.outset : 0)
    );
    const auto grown = fittedBarBody(available, vertical, 970);
    TEST_CHECK((vertical ? grown.height : grown.width) == 800);
    TEST_CHECK(fittedBarBody(available, vertical, 0).width == 0);

    bar.autoHide = BarAutoHide::On;
    const auto sliding = computeBarSurfaceSpec(bar, large.outset);
    TEST_CHECK((vertical ? sliding.marginTop : sliding.marginLeft) == 0);
    TEST_CHECK((vertical ? sliding.marginBottom : sliding.marginRight) == 0);
    const auto inset = barBodyRect(bar, vertical ? extent : 824, vertical ? 824 : extent);
    TEST_CHECK((vertical ? inset.y : inset.x) == 12);
    TEST_CHECK((vertical ? inset.height : inset.width) == 800);
    const auto dock = fittedBarBody(inset, vertical, 200);
    TEST_CHECK((vertical ? dock.y : dock.x) == 312);
    bar.autoHide = BarAutoHide::Off;
  }
}
