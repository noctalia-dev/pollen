#pragma once

#include "capture/annotation_tools.h"
#include "capture/screenshot_image.h"

#include <vector>

struct wl_output;

namespace capture {

  // What the annotator draws over: nothing (Live), each output's frozen frame (Frozen) or one
  // image on one output (Image), and whether the captured cursor is shown in them.
  class AnnotationCaptures {
  public:
    [[nodiscard]] AnnotationMode mode() const noexcept { return m_mode; }
    // Empty selects Live, a non-empty list Frozen.
    void setFrozen(std::vector<FrozenScreenshot> frozen);
    // Image mode, shown on `output`.
    void setImage(ScreenshotImage image, wl_output* output);
    void dropImage() noexcept;
    // Back to Live with nothing captured.
    void clear();

    [[nodiscard]] wl_output* imageOutput() const noexcept { return m_imageOutput; }
    // The Image-mode capture the canvas is fitted to, or null when the canvas fills the surface.
    [[nodiscard]] const ScreencopyImage* fittedImage() const noexcept {
      return m_mode == AnnotationMode::Image ? &m_image.image : nullptr;
    }
    // The capture behind `output`, if any.
    [[nodiscard]] const ScreenshotImage* screenshot(wl_output* output) const;
    // The pixels behind `output` for the current cursor choice, or null without any.
    [[nodiscard]] const ScreencopyImage* background(wl_output* output) const;
    [[nodiscard]] const char* cursorTooltipKey(wl_output* output) const;

    [[nodiscard]] bool cursorVisible() const noexcept { return m_cursorVisible; }
    void setCursorVisible(bool visible) noexcept { m_cursorVisible = visible; }
    // Whether the cursor shows on `output`: the toggle where its capture allows one, otherwise
    // what the capture recorded.
    [[nodiscard]] bool cursorShown(wl_output* output) const;

  private:
    AnnotationMode m_mode = AnnotationMode::Live;
    std::vector<FrozenScreenshot> m_frozen;
    ScreenshotImage m_image;
    wl_output* m_imageOutput = nullptr;
    bool m_cursorVisible = false;
  };

} // namespace capture
