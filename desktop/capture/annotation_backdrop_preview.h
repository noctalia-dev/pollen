#pragma once

#include "capture/annotation_document.h"
#include "capture/screenshot_backdrop.h"

#include <optional>

class Image;
class Node;
class Renderer;

namespace capture {

  // Image-mode preview of the screenshot backdrop, drawn behind the canvas layers. It reuses the
  // export raster on a transparent stand-in for the capture, so the frame matches the delivered
  // image; the canvas layers cover the middle and only the frame shows.
  class AnnotationBackdropPreview {
  public:
    // Adds the hidden preview image to `canvas`, below anything added after it.
    void attach(Node& canvas);
    // Releases the uploaded frame and forgets the cache, ready for a scene rebuild.
    void reset(Renderer& renderer);
    // `canvasRect` is the canvas as displayed (surface coordinates); `deviceWidth`/`deviceHeight`
    // and `canvasScale` describe the capture behind it, `bufferScale` the output.
    void update(
        Renderer& renderer, const std::optional<ScreenshotBackdrop>& backdrop, const AnnotationRect& canvasRect,
        int deviceWidth, int deviceHeight, double canvasScale, float bufferScale
    );

  private:
    Image* m_image = nullptr;
    std::optional<ScreenshotBackdrop> m_backdrop;
    // Raster dimensions of the cached frame; placement re-maps it under zoom/pan.
    int m_frameWidth = 0;
    int m_frameHeight = 0;
    int m_standInWidth = 0;
    int m_standInHeight = 0;
    AnnotationRect m_canvas{};
  };

} // namespace capture
