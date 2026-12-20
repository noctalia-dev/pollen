#pragma once

#include "render/core/rgba_image.h"

#include <cstdint>
#include <optional>
#include <vector>

struct wl_output;

namespace screenshot {

  enum class CursorToggleStatus : std::uint8_t { Available, NotCaptured, CaptureFailed };

  struct CapturedImage {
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

  struct FrozenOutput {
    wl_output* output = nullptr;
    CapturedImage image;
  };

  struct CapturedCursor {
    bool visible = false;
    RgbaImage image;
    // Top left in the final, upright image. A cursor can be partially outside the frame.
    int x = 0;
    int y = 0;
  };

  CapturedImage composeCapturedCursor(RgbaImage background, CapturedCursor cursor, bool retainBackground = true);

} // namespace screenshot
