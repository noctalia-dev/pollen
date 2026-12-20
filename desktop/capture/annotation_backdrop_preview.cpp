#include "capture/annotation_backdrop_preview.h"

#include "capture/screencopy_capture.h"
#include "core/log.h"
#include "render/core/renderer.h"
#include "render/core/texture_manager.h"
#include "render/scene/node.h"
#include "ui/builders.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace capture {
  namespace {

    constexpr Logger kLog("annotate");

    // The preview frame is smooth (gradient, blurred shadow), so half device resolution is plenty.
    constexpr double kBackdropPreviewDownscale = 2.0;

  } // namespace

  void AnnotationBackdropPreview::attach(Node& canvas) {
    m_image = static_cast<Image*>(
        canvas.addChild(ui::image({.fit = ImageFit::Stretch, .width = 0.0F, .height = 0.0F, .visible = false}))
    );
  }

  void AnnotationBackdropPreview::reset(Renderer& renderer) {
    if (m_image != nullptr) {
      m_image->clear(renderer);
    }
    *this = AnnotationBackdropPreview{};
  }

  void AnnotationBackdropPreview::update(
      Renderer& renderer, const std::optional<ScreenshotBackdrop>& backdrop, const AnnotationRect& canvasRect,
      int deviceWidth, int deviceHeight, double canvasScale, float bufferScale
  ) {
    if (m_image == nullptr) {
      return;
    }
    if (!backdrop.has_value()) {
      m_image->setVisible(false);
      m_backdrop.reset();
      return;
    }
    const double downscale =
        std::max(1.0, (canvasScale / std::max(0.1, static_cast<double>(bufferScale))) * kBackdropPreviewDownscale);
    const auto scaled = [downscale](int pixels) { return static_cast<int>(std::lround(pixels / downscale)); };
    const int standInWidth = std::max(1, scaled(deviceWidth));
    const int standInHeight = std::max(1, scaled(deviceHeight));

    // The frame raster depends only on the capture size and the backdrop settings; zoom and
    // pan only re-place it below, so a re-render is skipped while the view is moving.
    const bool sameRect = m_canvas.x == canvasRect.x
        && m_canvas.y == canvasRect.y
        && m_canvas.width == canvasRect.width
        && m_canvas.height == canvasRect.height;
    if (m_backdrop != backdrop || m_standInWidth != standInWidth || m_standInHeight != standInHeight) {
      const ScreencopyImage standIn{
          .width = standInWidth,
          .height = standInHeight,
          .yInvert = false,
          .rgba = std::vector<std::uint8_t>(
              static_cast<std::size_t>(standInWidth) * static_cast<std::size_t>(standInHeight) * 4U, 0
          ),
      };
      ScreenshotBackdrop previewBackdrop = *backdrop;
      previewBackdrop.padding = scaled(backdrop->padding);
      previewBackdrop.cornerRadius = scaled(backdrop->cornerRadius);
      previewBackdrop.shadowBlur = scaled(backdrop->shadowBlur);
      previewBackdrop.shadowOffsetX = scaled(backdrop->shadowOffsetX);
      previewBackdrop.shadowOffsetY = scaled(backdrop->shadowOffsetY);
      const ScreencopyImage frame = applyScreenshotBackdrop(standIn, previewBackdrop);

      m_image->clear(renderer);
      if (!m_image->setSourceRaw(
              renderer, frame.rgba.data(), frame.rgba.size(), frame.width, frame.height, frame.width * 4,
              PixmapFormat::RGBA, false
          )) {
        kLog.warn("failed to upload screenshot backdrop preview");
        m_image->setVisible(false);
        return;
      }
      m_backdrop = backdrop;
      m_frameWidth = frame.width;
      m_frameHeight = frame.height;
      m_standInWidth = standInWidth;
      m_standInHeight = standInHeight;
    } else if (sameRect) {
      return;
    }

    // Map preview pixels onto the canvas so the stand-in lands exactly under it.
    const double unitX = canvasRect.width / standInWidth;
    const double unitY = canvasRect.height / standInHeight;
    m_image->setFit(ImageFit::Stretch);
    m_image->setSize(static_cast<float>(m_frameWidth * unitX), static_cast<float>(m_frameHeight * unitY));
    m_image->setPosition(
        static_cast<float>(canvasRect.x - (scaled(backdrop->padding) * unitX)),
        static_cast<float>(canvasRect.y - (scaled(backdrop->padding) * unitY))
    );
    m_image->setVisible(true);
    m_canvas = canvasRect;
  }

} // namespace capture
