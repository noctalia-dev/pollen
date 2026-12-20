#include "capture/screenshot_compose.h"

#include "capture/pointer_cursor_capture.h"
#include "capture/screenshot_geometry.h"
#include "render/core/image_resize.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

  using capture::CursorToggleStatus;
  using capture::ScreenshotImage;

  const capture::FrozenScreenshot*
  findFrozenScreenshot(const std::vector<capture::FrozenScreenshot>& screenshots, wl_output* output) {
    for (auto& entry : screenshots) {
      if (entry.output == output) {
        return &entry;
      }
    }
    return nullptr;
  }

  [[nodiscard]] bool resampleRgbaImage(ScreencopyImage& image, int targetWidth, int targetHeight) {
    if (targetWidth <= 0 || targetHeight <= 0 || image.width <= 0 || image.height <= 0) {
      return false;
    }
    if (image.width == targetWidth && image.height == targetHeight) {
      return true;
    }

    std::vector<std::uint8_t> resized =
        resizeToRgba(image.rgba.data(), image.width, image.height, ResizeSourceLayout::Rgba, targetWidth, targetHeight);
    if (resized.empty()) {
      return false;
    }

    image.width = targetWidth;
    image.height = targetHeight;
    image.rgba = std::move(resized);
    return true;
  }

  [[nodiscard]] bool resampleScreenshotImage(ScreenshotImage& image, int width, int height) {
    return resampleRgbaImage(image.image, width, height)
        && (!image.alternative || resampleRgbaImage(*image.alternative, width, height));
  }

  void blitOpaqueRgba(ScreencopyImage& canvas, int destX, int destY, const ScreencopyImage& source) {
    if (destX < 0 || destY < 0 || source.width <= 0 || source.height <= 0) {
      return;
    }
    const int copyWidth = std::min(source.width, canvas.width - destX);
    const int copyHeight = std::min(source.height, canvas.height - destY);
    if (copyWidth <= 0 || copyHeight <= 0) {
      return;
    }

    for (int y = 0; y < copyHeight; ++y) {
      const auto* srcRow =
          source.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(source.width) * 4U;
      auto* dstRow = canvas.rgba.data()
          + (static_cast<std::size_t>(destY + y) * static_cast<std::size_t>(canvas.width)
             + static_cast<std::size_t>(destX))
              * 4U;
      std::memcpy(dstRow, srcRow, static_cast<std::size_t>(copyWidth) * 4U);
    }
  }

  template <typename Piece>
  capture::ScreenshotImage makeScreenshotCanvas(int width, int height, std::vector<Piece>& pieces) {
    capture::ScreenshotImage canvas{
        .image = {.width = width, .height = height},
        .cursorVisible = pieces.front().image.cursorVisible,
        .cursorStatus = capture::CursorToggleStatus::Available,
    };
    for (const auto& piece : pieces) {
      if (!piece.image.canToggleCursor()) {
        canvas.cursorStatus = piece.image.cursorStatus;
        break;
      }
    }
    const std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U;
    canvas.image.rgba.assign(bytes, 0);
    const bool hasCursor =
        std::ranges::any_of(pieces, [](const auto& piece) { return piece.image.alternative.has_value(); });
    if (canvas.canToggleCursor() && hasCursor) {
      canvas.alternative = ScreencopyImage{.width = width, .height = height};
      canvas.alternative->rgba.assign(bytes, 0);
    } else {
      for (auto& piece : pieces) {
        if (piece.image.alternative && piece.image.cursorVisible != canvas.cursorVisible) {
          std::swap(piece.image.image, *piece.image.alternative);
          piece.image.cursorVisible = canvas.cursorVisible;
        }
        piece.image.alternative.reset();
      }
    }
    return canvas;
  }

  void blitScreenshot(capture::ScreenshotImage& canvas, int x, int y, const capture::ScreenshotImage& source) {
    blitOpaqueRgba(canvas.image, x, y, source.imageForCursor(canvas.cursorVisible));
    if (canvas.alternative) {
      blitOpaqueRgba(*canvas.alternative, x, y, source.imageForCursor(!canvas.cursorVisible));
    }
  }

  int scaleLogicalFloor(int logical, double scale) {
    return static_cast<int>(std::floor(static_cast<double>(logical) * scale));
  }

  int scaleLogicalCeil(int logical, double scale) {
    return static_cast<int>(std::ceil(static_cast<double>(logical) * scale));
  }

} // namespace

namespace capture {

  std::vector<RegionIntersectTarget> intersectGlobalRegion(const WaylandConnection& wayland, LogicalRect globalRegion) {
    const int globalX0 = globalRegion.x;
    const int globalY0 = globalRegion.y;
    const int globalX1 = globalRegion.x + globalRegion.width;
    const int globalY1 = globalRegion.y + globalRegion.height;

    std::vector<RegionIntersectTarget> targets;
    for (const auto& out : wayland.outputs()) {
      if (out.output == nullptr || out.logicalWidth <= 0 || out.logicalHeight <= 0) {
        continue;
      }
      const int ix0 = std::max(globalX0, out.logicalX);
      const int iy0 = std::max(globalY0, out.logicalY);
      const int ix1 = std::min(globalX1, out.logicalX + out.logicalWidth);
      const int iy1 = std::min(globalY1, out.logicalY + out.logicalHeight);
      if (ix1 <= ix0 || iy1 <= iy0) {
        continue;
      }
      targets.push_back(
          RegionIntersectTarget{
              .output = out.output,
              .localRegion = {
                  .x = ix0 - out.logicalX,
                  .y = iy0 - out.logicalY,
                  .width = ix1 - ix0,
                  .height = iy1 - iy0,
              },
          }
      );
    }
    return targets;
  }

  std::optional<ScreenshotImage> composeGlobalRegion(LogicalRect globalRegion, std::vector<GlobalRegionPiece> pieces) {
    if (globalRegion.width <= 0 || globalRegion.height <= 0 || pieces.empty()) {
      return std::nullopt;
    }

    if (pieces.size() == 1) {
      return std::move(pieces.front().image);
    }

    double canvasScale = 1.0;
    for (const auto& piece : pieces) {
      if (piece.output == nullptr || piece.localRegion.width <= 0 || piece.localRegion.height <= 0) {
        return std::nullopt;
      }
      // Canvas density comes from the outputs' mode/logical extents, so crop rounding on a
      // small piece near a seam cannot inflate the canvas. Odd transforms swap the mode axes.
      const bool rotated = (piece.output->effectiveTransform() & 1) != 0;
      const int modeWidth = rotated ? piece.output->height : piece.output->width;
      const int modeHeight = rotated ? piece.output->width : piece.output->height;
      const double outputScale = piece.output->configuredScale();
      canvasScale = std::max({
          canvasScale,
          devicePixelsPerLogicalUnit(modeWidth, piece.output->logicalWidth, outputScale),
          devicePixelsPerLogicalUnit(modeHeight, piece.output->logicalHeight, outputScale),
      });
    }

    const int canvasWidth = scaleLogicalCeil(globalRegion.width, canvasScale);
    const int canvasHeight = scaleLogicalCeil(globalRegion.height, canvasScale);
    if (canvasWidth <= 0 || canvasHeight <= 0) {
      return std::nullopt;
    }

    auto canvas = makeScreenshotCanvas(canvasWidth, canvasHeight, pieces);

    for (auto& piece : pieces) {
      const int globalPieceX = piece.output->logicalX + piece.localRegion.x;
      const int globalPieceY = piece.output->logicalY + piece.localRegion.y;
      const int offsetX = globalPieceX - globalRegion.x;
      const int offsetY = globalPieceY - globalRegion.y;
      const int destX = scaleLogicalFloor(offsetX, canvasScale);
      const int destY = scaleLogicalFloor(offsetY, canvasScale);
      const int targetWidth = scaleLogicalCeil(offsetX + piece.localRegion.width, canvasScale) - destX;
      const int targetHeight = scaleLogicalCeil(offsetY + piece.localRegion.height, canvasScale) - destY;
      if (!resampleScreenshotImage(piece.image, targetWidth, targetHeight)) {
        return std::nullopt;
      }
      blitScreenshot(canvas, destX, destY, piece.image);
    }

    return canvas;
  }

  std::optional<ScreenshotImage> stitchOutputFrames(std::vector<CapturedOutputFrame> frames) {
    if (frames.empty()) {
      return std::nullopt;
    }

    for (const auto& frame : frames) {
      if (frame.output == nullptr || frame.output->logicalWidth <= 0 || frame.output->logicalHeight <= 0) {
        return std::nullopt;
      }
    }

    if (frames.size() == 1) {
      return std::move(frames.front().image);
    }

    // Stitch in physical pixels: pick a uniform canvas density equal to the highest captured
    // scale so the sharpest monitor keeps its full resolution. Each logical layout coordinate is
    // multiplied by this density; lower-density outputs are upscaled to keep the layout aligned.
    double canvasScale = 1.0;
    for (const auto& frame : frames) {
      const double scaleX =
          static_cast<double>(frame.image.image.width) / static_cast<double>(frame.output->logicalWidth);
      const double scaleY =
          static_cast<double>(frame.image.image.height) / static_cast<double>(frame.output->logicalHeight);
      canvasScale = std::max({canvasScale, scaleX, scaleY});
    }

    int minLogicalX = frames.front().output->logicalX;
    int minLogicalY = frames.front().output->logicalY;
    for (const auto& frame : frames) {
      minLogicalX = std::min(minLogicalX, frame.output->logicalX);
      minLogicalY = std::min(minLogicalY, frame.output->logicalY);
    }

    const auto outputPixelRect = [canvasScale, minLogicalX, minLogicalY](const WaylandOutput& output) {
      const int offsetX = output.logicalX - minLogicalX;
      const int offsetY = output.logicalY - minLogicalY;
      const int x = scaleLogicalFloor(offsetX, canvasScale);
      const int y = scaleLogicalFloor(offsetY, canvasScale);
      return LogicalRect{
          .x = x,
          .y = y,
          .width = scaleLogicalCeil(offsetX + output.logicalWidth, canvasScale) - x,
          .height = scaleLogicalCeil(offsetY + output.logicalHeight, canvasScale) - y,
      };
    };

    int canvasWidth = 0;
    int canvasHeight = 0;
    for (auto& frame : frames) {
      const LogicalRect pixelRect = outputPixelRect(*frame.output);
      canvasWidth = std::max(canvasWidth, pixelRect.x + pixelRect.width);
      canvasHeight = std::max(canvasHeight, pixelRect.y + pixelRect.height);
    }

    if (canvasWidth <= 0 || canvasHeight <= 0) {
      return std::nullopt;
    }

    auto canvas = makeScreenshotCanvas(canvasWidth, canvasHeight, frames);

    for (auto& frame : frames) {
      const LogicalRect pixelRect = outputPixelRect(*frame.output);
      if (!resampleScreenshotImage(frame.image, pixelRect.width, pixelRect.height)) {
        return std::nullopt;
      }
      blitScreenshot(canvas, pixelRect.x, pixelRect.y, frame.image);
    }

    return canvas;
  }

  // A color disc for the color-pick notification, in place of the generic bell. The thin ring is the
  // color shifted toward black (light colors) or white (dark colors), so the disc reads on any card.

  std::optional<ScreenshotImage> cropFrozenRegion(
      const WaylandConnection& wayland, const std::vector<FrozenScreenshot>& frozen, wl_output* output,
      LogicalRect region
  ) {
    const auto* screenshot = findFrozenScreenshot(frozen, output);
    const auto* out = wayland.findOutputByWl(output);
    if (screenshot == nullptr || out == nullptr) {
      return std::nullopt;
    }
    return cropScreenshotImage(screenshot->image, out->logicalWidth, out->logicalHeight, region);
  }

  std::optional<ScreenshotImage> cropFrozenGlobalRegion(
      const WaylandConnection& wayland, const std::vector<FrozenScreenshot>& frozen, LogicalRect globalRegion
  ) {
    const auto targets = intersectGlobalRegion(wayland, globalRegion);
    if (targets.empty()) {
      return std::nullopt;
    }
    std::vector<GlobalRegionPiece> pieces;
    pieces.reserve(targets.size());
    for (const auto& target : targets) {
      auto cropped = cropFrozenRegion(wayland, frozen, target.output, target.localRegion);
      if (!cropped.has_value()) {
        return std::nullopt;
      }
      pieces.push_back(
          {.output = wayland.findOutputByWl(target.output),
           .localRegion = target.localRegion,
           .image = std::move(*cropped)}
      );
    }
    return composeGlobalRegion(globalRegion, std::move(pieces));
  }

  ScreenshotImage screenshotFromNativeFrame(UmbrielScreenshots::Frame frame, bool showCursor, bool annotate) {
    ScreenshotImage image{.image = std::move(frame.image)};
    if (showCursor || annotate) {
      image = composeCapturedCursor(std::move(image.image), std::move(frame.cursor), annotate);
      if (showCursor && image.alternative) {
        std::swap(image.image, *image.alternative);
      }
      image.cursorVisible = showCursor;
    }
    return image;
  }

  RegionCanvasSize
  selectionCanvasSize(const WaylandConnection& wayland, int globalX0, int globalY0, int globalX1, int globalY1) {
    // The saved file's dimensions: one touched output's crop passes through, several compose onto a
    // uniform-density canvas. Odd transforms swap the mode axes relative to the oriented frame.
    std::vector<RegionPieceRatio> coveredPieces;
    for (const auto& output : wayland.outputs()) {
      const int oLeft = output.logicalX;
      const int oTop = output.logicalY;
      const int oRight = output.logicalX + output.logicalWidth;
      const int oBottom = output.logicalY + output.logicalHeight;
      const int px0 = std::max(globalX0, oLeft);
      const int py0 = std::max(globalY0, oTop);
      const int px1 = std::min(globalX1, oRight);
      const int py1 = std::min(globalY1, oBottom);
      if (px1 <= px0 || py1 <= py0) {
        continue;
      }
      const bool rotated = (output.effectiveTransform() & 1) != 0;
      const int modeW = rotated ? output.height : output.width;
      const int modeH = rotated ? output.width : output.height;
      const double outputScale = output.configuredScale();
      const double scaleX = devicePixelsPerLogicalUnit(modeW, output.logicalWidth, outputScale);
      const double scaleY = devicePixelsPerLogicalUnit(modeH, output.logicalHeight, outputScale);
      coveredPieces.push_back(
          RegionPieceRatio{
              .cropWidth = deviceSelectionExtent(px0 - oLeft, px1 - oLeft, scaleX, modeW),
              .cropHeight = deviceSelectionExtent(py0 - oTop, py1 - oTop, scaleY, modeH),
              .outputWidth = modeW,
              .outputLogicalWidth = output.logicalWidth,
              .outputHeight = modeH,
              .outputLogicalHeight = output.logicalHeight,
              .outputScale = outputScale,
          }
      );
    }
    return regionCanvasSize(globalX1 - globalX0, globalY1 - globalY0, coveredPieces);
  }

} // namespace capture
