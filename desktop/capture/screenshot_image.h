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

struct RgbaImage {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;
};

namespace capture {

  enum class ConfirmAction : std::uint8_t { None, ForceClipboard, ForceSave };

  enum class CursorToggleStatus : std::uint8_t { Available, NotCaptured, CaptureFailed };

  struct ScreenshotImage {
    // Images are oriented to logical output coordinates at native pixel resolution.
    RgbaImage image;
    // An available capture needs no second image when the cursor is outside it.
    std::optional<RgbaImage> alternative;
    bool cursorVisible = false;
    CursorToggleStatus cursorStatus = CursorToggleStatus::NotCaptured;

    bool canToggleCursor() const noexcept { return cursorStatus == CursorToggleStatus::Available; }

    const RgbaImage& imageForCursor(bool visible) const noexcept {
      return canToggleCursor() && alternative && visible != cursorVisible ? *alternative : image;
    }
  };

  struct FrozenScreenshot {
    wl_output* output = nullptr;
    ScreenshotImage image;
  };

  struct CapturedCursor {
    bool visible = false;
    RgbaImage image;
    // Top left in the final, upright image. A cursor can be partially outside the frame.
    int x = 0;
    int y = 0;
  };

  ScreenshotImage composeCapturedCursor(RgbaImage background, CapturedCursor cursor, bool retainBackground = true);

} // namespace capture
