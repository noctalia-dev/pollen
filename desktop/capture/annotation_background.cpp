#include "capture/annotation_background.h"

#include <utility>

namespace capture {

  void AnnotationBackground::setFrozen(std::vector<FrozenScreenshot> frozen) {
    m_frozen = std::move(frozen);
    m_mode = m_frozen.empty() ? AnnotationMode::Live : AnnotationMode::Frozen;
  }

  void AnnotationBackground::setImage(ScreenshotImage image, wl_output* output) {
    m_frozen.clear();
    m_mode = AnnotationMode::Image;
    m_image = std::move(image);
    if (!m_image.canToggleCursor()) {
      m_cursorVisible = m_image.cursorVisible;
    }
    m_imageOutput = output;
  }

  void AnnotationBackground::dropImage() noexcept {
    m_image = ScreenshotImage{};
    m_imageOutput = nullptr;
  }

  void AnnotationBackground::clear() {
    m_frozen.clear();
    dropImage();
    m_mode = AnnotationMode::Live;
  }

  const ScreenshotImage* AnnotationBackground::screenshot(wl_output* output) const {
    switch (m_mode) {
    case AnnotationMode::Live:
      return nullptr;
    case AnnotationMode::Image:
      return m_image.image.width > 0 ? &m_image : nullptr;
    case AnnotationMode::Frozen:
      break;
    }
    for (const auto& frozen : m_frozen) {
      if (frozen.output == output) {
        return &frozen.image;
      }
    }
    return nullptr;
  }

  const RgbaImage* AnnotationBackground::background(wl_output* output) const {
    const ScreenshotImage* image = screenshot(output);
    if (image == nullptr) {
      return nullptr;
    }
    const RgbaImage& chosen = image->imageForCursor(m_cursorVisible);
    return chosen.rgba.empty() ? nullptr : &chosen;
  }

  const char* AnnotationBackground::cursorTooltipKey(wl_output* output) const {
    if (m_mode == AnnotationMode::Live) {
      return "bar.annotate.cursor-live";
    }
    const ScreenshotImage* image = screenshot(output);
    if (image == nullptr) {
      return "bar.annotate.cursor-not-captured";
    }
    if (image->canToggleCursor()) {
      return "bar.annotate.cursor";
    }
    switch (image->cursorStatus) {
    case CursorToggleStatus::CaptureFailed:
      return "bar.annotate.cursor-capture-failed";
    case CursorToggleStatus::Available:
    case CursorToggleStatus::NotCaptured:
      return "bar.annotate.cursor-not-captured";
    }
    return "bar.annotate.cursor-not-captured";
  }

  bool AnnotationBackground::cursorShown(wl_output* output) const {
    if (m_mode == AnnotationMode::Image) {
      return m_image.canToggleCursor() ? m_cursorVisible : m_image.cursorVisible;
    }
    if (const ScreenshotImage* image = screenshot(output); image != nullptr) {
      return image->canToggleCursor() ? m_cursorVisible : image->cursorVisible;
    }
    return m_cursorVisible;
  }

} // namespace capture
