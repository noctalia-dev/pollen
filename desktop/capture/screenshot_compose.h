#pragma once

#include "capture/screenshot_image.h"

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

} // namespace capture
