#include "shell/desktop/desktop_widget_layout.h"
#include "test_check.h"

#include <array>
#include <numbers>
#include <utility>

namespace {
  using namespace desktop_widgets;
  using Anchor = DesktopWidgetAnchor;

  void testAnchors() {
    const WaylandOutput output{.logicalWidth = 1001, .logicalHeight = 801, .logicalX = -1920, .logicalY = 50};
    struct Drop {
      Anchor anchor;
      float cx;
      float cy;
    };
    constexpr Drop drops[] = {
        {Anchor::TopLeft, 67.75F, 36.5F},       {Anchor::TopCenter, 518, 36.5F},
        {Anchor::TopRight, 933.25F, 36.5F},     {Anchor::CenterLeft, 67.75F, 411.75F},
        {Anchor::Center, 518, 411.75F},         {Anchor::CenterRight, 933.25F, 411.75F},
        {Anchor::BottomLeft, 67.75F, 764.5F},   {Anchor::BottomCenter, 518, 764.5F},
        {Anchor::BottomRight, 933.25F, 764.5F},
    };
    for (const auto& [anchor, x, y] : drops) {
      DesktopWidgetState state;
      placeWidget(state, output, 100.5F, 50.5F, x, y);
      TEST_CHECK(state.anchor == anchor && state.offsetX == 17.5F && state.offsetY == 11.25F);
      const auto center = resolvePlacement(state, output, 100.5F, 50.5F);
      TEST_CHECK(center.cx == x && center.cy == y);
    }

    const auto surface = resolveSurfaceGeometry({}, output, 100, 50);
    TEST_CHECK(surface.marginLeft == 450 && surface.marginTop == 375);
    TEST_CHECK(surface.surfaceWidth == 101 && surface.surfaceHeight == 51);
    TEST_CHECK(surface.contentOffsetX == 50.5F && surface.contentOffsetY == 25.5F);
  }

  void testDisplayChanges() {
    WaylandOutput output{.width = 2560, .height = 1440, .logicalWidth = 2560, .logicalHeight = 1440};
    DesktopWidgetState clock;
    TEST_CHECK(resolvePlacement(clock, output, 100, 50).cx == 1280);
    output.logicalWidth = 3440;
    TEST_CHECK(resolvePlacement(clock, output, 100, 50).cx == 1720);

    DesktopWidgetState state{.anchor = Anchor::TopRight, .offsetX = 32, .offsetY = 32};
    TEST_CHECK(resolvePlacement(state, output, 100, 50).cx == 3358);
    TEST_CHECK(resolvePlacement(state, output, 200, 50).cx == 3308);
    state.rotationRad = std::numbers::pi_v<float> / 2;
    const auto rotated = resolvePlacement(state, output, 200, 50);
    TEST_NEAR(rotated.cx, 3383.0F, 0.001F);
    TEST_NEAR(rotated.cy, 132.0F, 0.001F);
    DesktopWidgetState dropped{.rotationRad = state.rotationRad};
    placeWidget(dropped, output, 200, 50, rotated.cx, rotated.cy);
    TEST_CHECK(dropped.anchor == Anchor::TopRight);
    TEST_NEAR(dropped.offsetX, 32.0F, 0.001F);
    TEST_NEAR(dropped.offsetY, 32.0F, 0.001F);

    const auto saved = state;
    output.headTransform = 1;
    output.configuredScaleNumerator = 180;
    output.logicalWidth = 960;
    output.logicalHeight = 1707;
    const auto portrait = resolvePlacement(clock, output, 100, 50);
    TEST_CHECK(portrait.cx == 480 && portrait.cy == 853.5F);
    output.logicalWidth = 60;
    output.logicalHeight = 100;
    const auto clamped = resolvePlacement(state, output, 200, 50);
    TEST_NEAR(clamped.cx, 25.0F, 0.001F);
    TEST_CHECK(clamped.cy == 50);
    const auto clipped = resolveSurfaceGeometry(state, output, 200, 50);
    TEST_CHECK(clipped.marginTop == 0 && clipped.surfaceHeight == 100 && clipped.contentOffsetY == 50);
    output.logicalWidth = 3440;
    output.logicalHeight = 1440;
    const auto restored = resolvePlacement(state, output, 200, 50);
    TEST_CHECK(state == saved && restored.cx == rotated.cx && restored.cy == rotated.cy);
  }

  void testCanvas() {
    DesktopWidgetProfile profile;
    DesktopWidgetState widget{.outputName = "DP-1", .anchor = Anchor::TopLeft, .offsetX = 600, .offsetY = 300};
    WaylandOutput output{.logicalWidth = 3840, .logicalHeight = 2160};
    ensureCanvas(profile, widget, output);
    widget.outputName = "dp-1";
    const auto saved = widget;
    struct Mode {
      int width, height;
      float scale;
    };
    constexpr Mode modes[] = {
        {2560, 1440, 2.0F / 3}, {1920, 1080, 0.5F}, {3440, 1440, 2.0F / 3},
        {2160, 3840, 0.5625F},  {7680, 4320, 2.0F}, {3840, 2160, 1.0F},
    };
    for (const auto& mode : modes) {
      output.logicalWidth = mode.width;
      output.logicalHeight = mode.height;
      ensureCanvas(profile, widget, output);
      const float scale = canvasScale(profile, widget, output);
      TEST_CHECK(scale == mode.scale && profile.canvases.size() == 1);
      const auto position = resolvePlacement(widget, output, 900 * scale, 300 * scale, scale);
      TEST_NEAR(position.cx, 1050 * mode.scale, 0.001F);
      TEST_NEAR(position.cy, 450 * mode.scale, 0.001F);
    }
    TEST_CHECK(widget == saved);
    output.logicalWidth = 2560;
    output.logicalHeight = 1440;
    const float scale = canvasScale(profile, widget, output);
    placeWidget(widget, output, 600, 200, 2100, 260, true, true, true, scale);
    TEST_CHECK(widget.anchor == Anchor::TopRight);
    TEST_NEAR(widget.offsetX, 240.0F, 0.001F);
    TEST_NEAR(widget.offsetY, 240.0F, 0.001F);
    output.logicalWidth = 3840;
    output.logicalHeight = 2160;
    const auto surface = resolveSurfaceGeometry(widget, output, 900, 300, canvasScale(profile, widget, output));
    TEST_CHECK(surface.marginLeft == 2700 && surface.marginTop == 240);
    widget.outputName = "DP-2";
    ensureCanvas(profile, widget, output);
    output.logicalWidth = 1920;
    output.logicalHeight = 1080;
    DesktopWidgetProfile other;
    ensureCanvas(other, widget, output);
    TEST_CHECK(canvasScale(profile, widget, output) == 0.5F);
    TEST_CHECK(canvasScale(other, widget, output) == 1.0F);
  }

  void testManualPlacement() {
    WaylandOutput output{.logicalWidth = 1000, .logicalHeight = 800};
    DesktopWidgetState state;
    placeWidget(state, output, 100, 100, 275, 575);
    TEST_CHECK(state.anchor == Anchor::Center && state.offsetX == -225 && state.offsetY == 175);
    state.anchor = Anchor::TopRight;
    placeWidget(state, output, 100, 100, 275, 575, false);
    TEST_CHECK(state.offsetX == 675 && state.offsetY == 525);
    const auto reanchored = resolvePlacement(state, output, 100, 100);
    TEST_CHECK(reanchored.cx == 275 && reanchored.cy == 575);

    output.logicalWidth = 300;
    const auto clamped = resolvePlacement(state, output, 100, 100);
    TEST_CHECK(clamped.cx == 50);
    placeWidget(state, output, 100, 100, clamped.cx, 60, true, false, true);
    output.logicalWidth = 1000;
    const auto moved = resolvePlacement(state, output, 100, 100);
    TEST_CHECK(moved.cx == 275 && moved.cy == 60);

    // A fixed-pivot resize is not a drag through the edge.
    placeWidget(state, output, 300, 200, 970, 40, false);
    TEST_CHECK(state.anchor == Anchor::TopRight && state.offsetX == 0 && state.offsetY == 0);
    placeWidget(state, output, 300, 200, 970, 40);
    TEST_CHECK(state.anchor == Anchor::TopRight && state.offsetX == -120 && state.offsetY == -60);
    const auto smaller = resolvePlacement(state, output, 100, 40);
    TEST_CHECK(smaller.cx == 1000 && smaller.cy == 0);
    placeWidget(state, output, 200, 100, -20, 820);
    TEST_CHECK(state.anchor == Anchor::BottomLeft && state.offsetX == -100 && state.offsetY == -50);
    const auto visible = resolveSurfaceGeometry(state, output, 200, 100);
    TEST_CHECK(visible.marginLeft == 0 && visible.marginTop == 750);
    TEST_CHECK(visible.surfaceWidth == 100 && visible.surfaceHeight == 50);
    TEST_CHECK(visible.contentOffsetX == 0 && visible.contentOffsetY == 50);
    state.offsetX = 1500;
    state.offsetY = 1500;
    const auto opposite = resolvePlacement(state, output, 200, 100);
    TEST_CHECK(opposite.cx == 900 && opposite.cy == 50);
    state.anchor = Anchor::Center;
    const auto centered = resolvePlacement(state, output, 200, 100);
    TEST_CHECK(centered.cx == 900 && centered.cy == 750);
  }

  void testBindings() {
    std::array<WaylandOutput, 2> outputs;
    auto& [first, second] = outputs;
    for (auto& output : outputs) {
      output.output = reinterpret_cast<wl_output*>(&output);
      output.done = true;
      output.logicalWidth = 1200;
      output.logicalHeight = 800;
    }
    first.name = 47;
    TEST_CHECK(outputBinding(outputs, first).empty());
    TEST_CHECK(!selectOutput(outputs, "47").output && !selectOutput(outputs, "").output);
    first.connectorName = "DP-1";
    second.connectorName = "DP-2";
    first.description = "Acme Studio XL ABC";
    const auto port = outputBinding(outputs, first);
    TEST_CHECK(port == "DP-1" && isPortBinding("dp-1", first));
    TEST_CHECK(!selectOutput(outputs, "Acme Studio XL ABC").output);
    TEST_CHECK(!selectOutput(outputs, "Unknown Unknown Unknown").output);

    first.make = second.make = "Acme";
    first.model = second.model = "Studio XL";
    first.serialNumber = "ABC";
    second.serialNumber = "DEF";
    const auto binding = outputBinding(outputs, first);
    TEST_CHECK(binding == "Acme Studio XL ABC");
    TEST_CHECK(!selectOutput({}, binding).output);
    TEST_CHECK(selectOutput(outputs, "acme studio xl abc").output == &first);
    TEST_CHECK(!selectOutput(outputs, "Studio XL").output && !selectOutput(outputs, "ABC").output);
    TEST_CHECK(!selectOutput(outputs, "Acme Studio XL ABC ").output);
    std::swap(first.serialNumber, second.serialNumber);
    TEST_CHECK(selectOutput(outputs, binding).output == &second);
    TEST_CHECK(selectOutput(outputs, port).output == &first);
    second.serialNumber = "replacement";
    TEST_CHECK(!selectOutput(outputs, binding).output);
    first.serialNumber.clear();
    TEST_CHECK(outputBinding(outputs, first) == "Acme Studio XL Unknown");
    TEST_CHECK(selectOutput(outputs, "Acme Studio XL unknown").output == &first);
    first.serialNumber = "abc";
    second.serialNumber = "ABC";
    const auto duplicate = selectOutput(outputs, binding);
    TEST_CHECK(duplicate.ambiguous && !duplicate.output);
    TEST_CHECK(outputBinding(outputs, first) == "DP-1" && outputBinding(outputs, second) == "DP-2");
    second.serialNumber = "DEF";
    first.logicalWidth = 0;
    first.width = 1920;
    TEST_CHECK(!selectOutput(outputs, binding).output);
    first.logicalWidth = 1200;
    first.done = false;
    TEST_CHECK(!selectOutput(outputs, binding).output);
    first.done = true;
    TEST_CHECK(selectOutput(outputs, binding).output == &first);
  }
} // namespace

int main() {
  testAnchors();
  testDisplayChanges();
  testCanvas();
  testManualPlacement();
  testBindings();
}
