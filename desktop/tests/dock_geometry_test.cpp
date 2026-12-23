#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/widgets/dock/pin_drag.h"
#include "test_check.h"

#include <array>

int main() {
  using namespace shell::dock;
  using pollen::desktop::ipc::dock::Appearance;
  DockWidgetOptions options;
  const auto slim = metrics(options, 34, 1, 1, 0);
  TEST_CHECK(!slim.magnified && slim.icon == 16 && slim.outset == 0);
  TEST_CHECK(!metrics(options, 47, 2, 1, 0).magnified);
  TEST_CHECK(metrics(options, 48, 1, 1, 0).magnified);
  TEST_CHECK(!metrics(options, 64, 1, .75F, 1).magnified);
  const auto large = metrics(options, 64, 2, 1, 0);
  TEST_CHECK(large.magnified && large.icon == 48 && static_cast<float>(large.outset) >= large.icon * .45F);
  // The built-in bottom bar must magnify in Auto, including with workspace groups.
  TEST_CHECK(metrics(options, 56, 1.75F, 1, 0).magnified);
  options.groupByWorkspace = true;
  TEST_CHECK(metrics(options, 56, 1.75F, 1, 0).magnified);
  // Activity marks fit between the icon and the border of an active group.
  for (const auto& size :
       {metrics(options, 24, 1, 1, 0), metrics(options, 34, 1, 1, 0), metrics(options, 34, 1.25F, 1, 0),
        metrics(options, 56, 1.75F, 1, 0)}) {
    const auto dot = mark(size, true);
    TEST_CHECK(dot.inset >= kActiveGroupBorder && dot.inset + dot.thickness <= (size.cross - size.icon) * .5F);
  }
  options.groupByWorkspace = false;
  options.appearance = Appearance::Compact;
  TEST_CHECK(metrics(options, 64, 2, 1, 0).outset == 0);
  options.appearance = Appearance::Magnified;
  TEST_CHECK(metrics(options, 34, 1, 1, 0).magnified);

  std::array<LensItem, 3> run{{{30}, {90}, {150}}};
  TEST_CHECK(animateRun(run, large, 90, 1.45F, .5F));
  TEST_CHECK(!animateRun(run, large, 90, 1.45F, 1));
  TEST_NEAR(run[1].zoom, 1.45F, .001F);
  TEST_NEAR(run[0].shift, -run[2].shift, .001F);
  TEST_CHECK(run[0].shift < 0 && run[0].zoom < run[1].zoom);
  TEST_CHECK(!animateRun(run, large, std::nullopt, 1.45F, 1));
  TEST_CHECK(run[1].zoom == 1 && run[0].shift == 0);
  // Wherever the pointer is, icons stay within pad of the run's ends.
  options.magnificationScale = 2;
  const auto strong = metrics(options, 56, 1.75F, 1, 0);
  std::array<LensItem, 2> pair{{{strong.pitch * .5F}, {strong.pitch * 1.5F}}};
  for (float at = 0; at <= 2 * strong.pitch; at += 4) {
    animateRun(pair, strong, at, 2, 1);
    for (const auto& item : pair) {
      const float extent = strong.icon * item.zoom * .5F;
      TEST_CHECK(item.center + item.shift - extent >= -strong.pad - .01F);
      TEST_CHECK(item.center + item.shift + extent <= 2 * strong.pitch + strong.pad + .01F);
    }
  }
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
  }
}
