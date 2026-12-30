#include "shell/panel/panel_placement.h"
#include "shell/wayland/layer_surface.h"
#include "test_check.h"

#include <array>
#include <initializer_list>

namespace {
  using namespace panel_placement;

  constexpr int kWidth = 1920;
  constexpr int kHeight = 1080;

  BarConfig bar(std::string name, std::string position, int thickness = 34, int ends = 100) {
    BarConfig config;
    config.name = std::move(name);
    config.position = std::move(position);
    config.thickness = thickness;
    config.marginEnds = LengthSpec::fromPixels(ends);
    return config;
  }

  BarConfig dock() {
    auto config = bar("dock", "bottom", 64, 12);
    config.fitContent = true;
    config.marginEdge = 8;
    return config;
  }

  BarSlot slot(const BarConfig& config, int length = 0) {
    return {
        .config = &config,
        .length = length,
        .layer = LayerShellLayer::Top,
        .joinable = true,
        .reserves = config.reserveSpace
    };
  }

  Request request(PanelPlacement placement, std::string position, std::string source = {}, int frame = 21) {
    return {
        .placement = placement,
        .position = std::move(position),
        .sourceBar = std::move(source),
        .width = 760,
        .height = 600,
        .outputWidth = kWidth,
        .outputHeight = kHeight,
        .frame = frame,
        .gap = 8,
        .radius = 12,
    };
  }

  int right(const InputRect& rect) { return rect.x + rect.width; }
  int bottom(const InputRect& rect) { return rect.y + rect.height; }

  // Where layer-shell puts the surface, given the space the bars leave.
  InputRect configured(const Placement& p, int left, int top, int rightInset, int bottomInset) {
    if (p.exclusiveZone < 0) {
      left = top = rightInset = bottomInset = 0;
    }
    InputRect rect = p.rect;
    rect.x =
        p.anchor & LayerShellAnchor::Left ? left + p.marginLeft : kWidth - rightInset - p.marginRight - p.rect.width;
    rect.y =
        p.anchor & LayerShellAnchor::Top ? top + p.marginTop : kHeight - bottomInset - p.marginBottom - p.rect.height;
    return rect;
  }

  constexpr std::array kPinned{"top_left",     "top_center",  "top_right",     "center_left",
                               "center_right", "bottom_left", "bottom_center", "bottom_right"};

  void testAttachedNamesAPlace() {
    const auto top = bar("top", "top");
    const auto bottomDock = dock();
    const std::array bars{slot(top), slot(bottomDock, 300)};
    // Whichever bar opened it, bottom left is the bottom left corner of the frame.
    for (const auto* source : {"", "top", "dock"}) {
      const auto p = resolve(request(PanelPlacement::Attached, "bottom_left", source), bars);
      TEST_CHECK(p.edge == "bottom" && p.hostBar.empty());
      TEST_CHECK(p.rect.x == 21 && bottom(p.rect) == kHeight - 21);
      TEST_CHECK(p.alignX == Align::Start && p.alignY == Align::End);
      TEST_CHECK(configured(p, 0, 34, 0, 72) == p.rect);
    }
    // Without a frame it touches the display edge, with or without bars.
    const auto bare = resolve(request(PanelPlacement::Attached, "center_right", "", 0), {});
    TEST_CHECK(bare.edge == "right" && right(bare.rect) == kWidth && bare.rect.y == (kHeight - 600) / 2);

    const auto hosted = resolve(request(PanelPlacement::Attached, "top_right", "dock"), bars);
    TEST_CHECK(hosted.hostBar == "top" && hosted.rect.y == 34);
    TEST_CHECK(right(hosted.rect) == kWidth - 100 - 24);
    TEST_CHECK(configured(hosted, 0, 34, 0, 72) == hosted.rect);
  }

  void testAttachedFollowsBar() {
    const auto top = bar("top", "top");
    const auto bottomDock = dock();
    std::array bars{slot(top), slot(bottomDock, 300)};
    auto follow = request(PanelPlacement::Attached, "auto", "dock");
    const auto p = resolve(follow, bars);
    TEST_CHECK(p.hostBar == "dock" && p.edge == "bottom" && bottom(p.rect) == kHeight - 72);
    TEST_CHECK(p.rect.x == (kWidth - 760) / 2);
    TEST_CHECK(configured(p, 0, 34, 0, 72) == p.rect);

    // A click wins over the position, and stays inside the screen.
    follow.position = "top_left";
    follow.anchor = {{1900, 1040}};
    const auto clicked = resolve(follow, bars);
    TEST_CHECK(clicked.hostBar == "dock" && right(clicked.rect) == kWidth - 21 && clicked.clickX == 1900.0F);
    for (const auto* position : {"top_left", "center"}) {
      auto floating = request(PanelPlacement::Floating, position, "dock");
      const auto placed = resolve(floating, bars);
      TEST_CHECK(!placed.clickX);
      floating.anchor = {{960, 1040}};
      const auto followed = resolve(floating, bars);
      TEST_CHECK(!followed.attached() && followed.clickX == 960.0F && followed.rect != placed.rect);
      TEST_CHECK(followed.rect.x == 960 - 380 && bottom(followed.rect) == kHeight - 72 - 8);
    }

    // A bar hidden for the session cannot host. Nothing to follow opens in the center.
    bars[0].joinable = bars[0].reserves = false;
    const auto centered = resolve(request(PanelPlacement::Attached, "auto", "top"), bars);
    TEST_CHECK(!centered.attached() && centered.exclusiveZone == -1);
    TEST_CHECK(centered.rect.x == (kWidth - 760) / 2 && centered.rect.y == (kHeight - 600) / 2);
  }

  void testWideDockIsNotCovered() {
    const auto bottomDock = dock();
    const std::array bars{slot(bottomDock, 1000)};
    const auto p = resolve(request(PanelPlacement::Attached, "bottom_left"), bars);
    TEST_CHECK(p.hostBar == "dock" && p.rect.x == 21 && bottom(p.rect) == kHeight - 72);
  }

  void testStackedAndCrossingBars() {
    const auto first = bar("first", "top", 30, 0);
    const auto second = bar("second", "top", 40, 0);
    const auto side = bar("side", "left", 50, 0);
    const std::array bars{slot(first), slot(second), slot(side)};
    const auto stacked = resolve(request(PanelPlacement::Attached, "auto", "first", 0), bars);
    TEST_CHECK(stacked.hostBar == "first" && stacked.rect.y == 70);
    TEST_CHECK(configured(stacked, 50, 70, 0, 0) == stacked.rect);
    // The side bar starts below the top ones, so its panel does too.
    auto low = request(PanelPlacement::Attached, "top_left", "side", 0);
    const auto beside = resolve(low, bars);
    TEST_CHECK(beside.hostBar == "side" && beside.rect.x == 50 && beside.rect.y == 70 + 24);
    TEST_CHECK(configured(beside, 50, 70, 0, 0) == beside.rect);
  }

  // No floating panel covers the frame or a bar, at any size, and it lands where the click shield expects it.
  void testFloatingClearsFrameAndBars() {
    const auto top = bar("top", "top");
    const auto side = bar("side", "right", 40, 0);
    const auto bottomDock = dock();
    const std::array bars{slot(top), slot(side), slot(bottomDock, 300)};
    for (const int frame : {0, 21, 32}) {
      for (const int size : {300, 5000}) {
        for (const auto* position : kPinned) {
          auto r = request(PanelPlacement::Floating, position, "", frame);
          r.width = r.height = size;
          const auto p = resolve(r, bars);
          TEST_CHECK(!p.attached());
          TEST_CHECK(p.rect.x >= frame + 8 && p.rect.y >= 34 + 8);
          TEST_CHECK(right(p.rect) <= kWidth - 40 - 8 && bottom(p.rect) <= kHeight - 72 - 8);
          TEST_CHECK(configured(p, 0, 34, 40, 72) == p.rect);
        }
        for (const auto* source : {"top", "side", "dock", ""}) {
          auto r = request(PanelPlacement::Floating, "auto", source, frame);
          r.width = r.height = size;
          r.anchor = {{5, 5}};
          const auto p = resolve(r, bars);
          TEST_CHECK(p.rect.x >= frame + 8 && p.rect.y >= std::max(34, frame) + 8);
          TEST_CHECK(right(p.rect) <= kWidth - 40 - 8 && bottom(p.rect) <= kHeight - 72 - 8);
          TEST_CHECK(configured(p, 0, 34, 40, 72) == p.rect);
        }
      }
    }
    // A frame thicker than what a bar reserves still wins on that edge.
    const auto thin = bar("thin", "top", 10, 0);
    const std::array thinBars{slot(thin)};
    const auto under = resolve(request(PanelPlacement::Floating, "top_left"), thinBars);
    TEST_CHECK(under.rect.y == 29 && configured(under, 0, 10, 0, 0) == under.rect);
    const auto joined = resolve(request(PanelPlacement::Attached, "auto", "thin"), thinBars);
    TEST_CHECK(joined.attached() && joined.hostBar.empty() && joined.rect.y == 21);
  }

  void testSourceBar() {
    auto bottomBar = bar("bottom", "bottom");
    bottomBar.startWidgets = bottomBar.endWidgets = {};
    bottomBar.centerWidgets = {"launcher", "dock"};
    auto top = bar("top", "top");
    top.startWidgets = {"my-wallpaper", "workspace_layout"};
    top.endWidgets = {makeGroupToken("g")};
    top.groups = {{.id = "g", .members = {"session"}}};
    std::unordered_map<std::string, WidgetConfig> widgets;
    widgets["my-wallpaper"].type = "wallpaper";
    std::array bars{slot(bottomBar), slot(top)};
    const auto source = [&](std::string_view panel, std::string_view anchor = {}, std::string_view opener = {}) {
      return sourceBar(bars, widgets, panel, anchor, opener);
    };
    // Opened without a bar: the one with the panel's widget, renamed or grouped, else the first.
    TEST_CHECK(source("wallpaper") == "top" && source("session") == "top");
    TEST_CHECK(source("workspace-layout") == "top");
    top.widgetOverrides["my-wallpaper"].settings["enabled"] = false;
    TEST_CHECK(source("wallpaper") == "bottom");
    widgets["my-wallpaper"].settings["enabled"] = false;
    top.widgetOverrides["my-wallpaper"].settings["enabled"] = true;
    TEST_CHECK(source("wallpaper") == "top");
    TEST_CHECK(source("launcher") == "bottom" && source("clipboard") == "bottom");
    // An opening bar beats the widget, and the anchor bar beats both.
    TEST_CHECK(source("wallpaper", "", "bottom") == "bottom");
    TEST_CHECK(source("wallpaper", "bottom", "top") == "bottom");
    // Removing the background keeps the group active, but disabling the group hides its widgets.
    top.groups[0].backgroundEnabled = false;
    TEST_CHECK(source("session") == "top");
    top.groups[0].enabled = false;
    TEST_CHECK(source("session") == "bottom");
    bars[1].joinable = false;
    TEST_CHECK(source("wallpaper") == "bottom");
    TEST_CHECK(sourceBar({}, widgets, "wallpaper", "", "").empty());
  }

  void testNarrowGapCloses() {
    const auto open = [](const BarConfig& host, float click, int frame) {
      auto r = request(PanelPlacement::Attached, "auto", host.name, frame);
      r.anchor = {click, click};
      return resolve(r, std::array{slot(host)});
    };
    for (const int frame : {0, 21}) {
      auto full = bar("full", "top", 34, 0);
      full.radiusBottomLeft = full.radiusBottomRight = 0;
      const auto left = open(full, 60, frame);
      TEST_CHECK(left.hostBar == "full" && left.rect.x == frame && left.snapX.end == 0.0F);
      TEST_CHECK(right(open(full, kWidth - 60, frame).rect) == kWidth - frame);
      // A gap with room for both curves stays, and the panel stays centered on the click.
      TEST_CHECK(open(full, static_cast<float>(frame + 380 + 23), frame).rect.x == frame);
      TEST_CHECK(open(full, static_cast<float>(frame + 380 + 24), frame).rect.x == frame + 24);
      // A smaller card closes a narrow gap too, but still follows the click past it.
      TEST_CHECK(left.snapX.apply(23, 200) == 0.0F && left.snapX.apply(24, 200) == 24.0F);
      TEST_CHECK(left.snapX.apply(199, 200) == 199.0F);

      const auto side = bar("side", "left", 34, 0);
      TEST_CHECK(open(side, 60, frame).rect.y == frame);
      TEST_CHECK(bottom(open(side, kHeight - 60, frame).rect) == kHeight - frame);

      auto pinned = request(PanelPlacement::Attached, "top_right", "", frame);
      TEST_CHECK(right(resolve(pinned, std::array{slot(full)}).rect) == kWidth - frame);
    }
    // Large bar corners keep the panel further in, which must not leave a gap either.
    auto round = bar("round", "top", 34, 0);
    round.radiusBottomLeft = 40;
    TEST_CHECK(open(round, 60, 0).rect.x == 0);
    // A bar that ends short of the edge keeps its own corner.
    TEST_CHECK(open(bar("short", "top", 34, 30), 60, 21).rect.x > 30);
  }

  void testFill() {
    const auto top = bar("top", "top");
    const std::array bars{slot(top)};
    auto r = request(PanelPlacement::Floating, "center_left");
    r.fillHeight = true;
    const auto p = resolve(r, bars);
    TEST_CHECK((p.anchor & LayerShellAnchor::Top) && (p.anchor & LayerShellAnchor::Bottom));
    TEST_CHECK(p.exclusiveZone == 0 && p.marginTop == 8 && p.marginBottom == 29);
    TEST_CHECK(p.rect.y == 42 && bottom(p.rect) == kHeight - 29);
  }
} // namespace

int main() {
  testAttachedNamesAPlace();
  testAttachedFollowsBar();
  testWideDockIsNotCovered();
  testStackedAndCrossingBars();
  testFloatingClearsFrameAndBars();
  testSourceBar();
  testNarrowGapCloses();
  testFill();
  return 0;
}
