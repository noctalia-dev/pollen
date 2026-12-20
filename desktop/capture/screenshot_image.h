#pragma once

#include <cstdint>
#include <optional>
#include <vector>

struct wl_output;

struct LogicalRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

struct ScreencopyImage {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;
};

namespace capture {

  enum class ConfirmAction : std::uint8_t { None, ForceClipboard, ForceSave };

  enum class CursorToggleStatus : std::uint8_t { Available, NotCaptured, CaptureFailed };

  struct ScreenshotImage {
    // Images are oriented to logical output coordinates at native pixel resolution.
    ScreencopyImage image;
    // An available capture needs no second image when the cursor is outside it.
    std::optional<ScreencopyImage> alternative;
    bool cursorVisible = false;
    CursorToggleStatus cursorStatus = CursorToggleStatus::NotCaptured;

    bool canToggleCursor() const noexcept { return cursorStatus == CursorToggleStatus::Available; }

    const ScreencopyImage& imageForCursor(bool visible) const noexcept {
      return canToggleCursor() && alternative && visible != cursorVisible ? *alternative : image;
    }
  };

  struct FrozenScreenshot {
    wl_output* output = nullptr;
    ScreenshotImage image;
  };

  struct CapturedCursor {
    bool visible = false;
    ScreencopyImage image;
    // Top left in the final, upright image. A cursor can be partially outside the frame.
    int x = 0;
    int y = 0;
  };

  ScreenshotImage
  composeCapturedCursor(ScreencopyImage background, CapturedCursor cursor, bool retainBackground = true);

} // namespace capture
