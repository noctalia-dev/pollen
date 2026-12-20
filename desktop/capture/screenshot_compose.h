#pragma once

#include "capture/screenshot_geometry.h"
#include "capture/screenshot_image.h"
#include "capture/umbriel_screenshots.h"

#include <optional>
#include <vector>

class WaylandConnection;
struct WaylandOutput;

// Assembles screenshots that span outputs from per-output captures.
namespace capture {

  struct CapturedOutputFrame {
    ScreenshotImage image;
    const WaylandOutput* output = nullptr;
  };

  struct RegionIntersectTarget {
    wl_output* output = nullptr;
    LogicalRect localRegion{};
  };

  struct GlobalRegionPiece {
    const WaylandOutput* output = nullptr;
    LogicalRect localRegion{};
    ScreenshotImage image;
  };

  // The part of a global logical region on each output, in output-local coordinates.
  [[nodiscard]] std::vector<RegionIntersectTarget>
  intersectGlobalRegion(const WaylandConnection& wayland, LogicalRect globalRegion);

  // One image of `globalRegion` at the highest output scale, from the per-output pieces.
  [[nodiscard]] std::optional<ScreenshotImage>
  composeGlobalRegion(LogicalRect globalRegion, std::vector<GlobalRegionPiece> pieces);

  // All outputs laid out at their logical positions.
  [[nodiscard]] std::optional<ScreenshotImage> stitchOutputFrames(std::vector<CapturedOutputFrame> frames);

  // A region of one output's frozen frame, in output-local logical coordinates.
  [[nodiscard]] std::optional<ScreenshotImage> cropFrozenRegion(
      const WaylandConnection& wayland, const std::vector<FrozenScreenshot>& frozen, wl_output* output,
      LogicalRect region
  );
  // A global logical region composed from the frozen frames of every output it touches.
  [[nodiscard]] std::optional<ScreenshotImage> cropFrozenGlobalRegion(
      const WaylandConnection& wayland, const std::vector<FrozenScreenshot>& frozen, LogicalRect globalRegion
  );

  // The compositor's native capture as a screenshot: the cursor is composed in when shown, and kept as the
  // alternative image for the annotator to toggle.
  [[nodiscard]] ScreenshotImage
  screenshotFromNativeFrame(UmbrielScreenshots::Frame frame, bool showCursor, bool annotate);

  // Pixel size of the file a selection over [globalX0, globalX1) x [globalY0, globalY1) produces.
  [[nodiscard]] RegionCanvasSize
  selectionCanvasSize(const WaylandConnection& wayland, int globalX0, int globalY0, int globalX1, int globalY1);

} // namespace capture
