#include "capture/screenshot_image.h"

#include <algorithm>
#include <utility>

namespace capture {

  ScreenshotImage composeCapturedCursor(ScreencopyImage background, CapturedCursor cursor, bool retainBackground) {
    if (!cursor.visible) {
      return ScreenshotImage{.image = std::move(background), .cursorStatus = CursorToggleStatus::Available};
    }
    ScreenshotImage result{
        .image = std::move(background),
        .cursorStatus = CursorToggleStatus::Available,
    };
    if (retainBackground) {
      result.alternative = result.image;
    } else {
      result.cursorVisible = true;
      result.cursorStatus = CursorToggleStatus::NotCaptured;
    }
    auto& painted = result.alternative ? *result.alternative : result.image;
    const std::int64_t left = cursor.x;
    const std::int64_t top = cursor.y;
    const auto x0 = static_cast<int>(std::clamp<std::int64_t>(left, 0, painted.width));
    const auto y0 = static_cast<int>(std::clamp<std::int64_t>(top, 0, painted.height));
    const auto x1 = static_cast<int>(std::clamp<std::int64_t>(left + cursor.image.width, 0, painted.width));
    const auto y1 = static_cast<int>(std::clamp<std::int64_t>(top + cursor.image.height, 0, painted.height));
    for (int destY = y0; destY < y1; ++destY) {
      for (int destX = x0; destX < x1; ++destX) {
        const auto* src = cursor.image.rgba.data()
            + (static_cast<std::size_t>(destY - top) * static_cast<std::size_t>(cursor.image.width)
               + static_cast<std::size_t>(destX - left))
                * 4U;
        if (src[3] == 0) {
          continue;
        }
        auto* dst = painted.rgba.data()
            + (static_cast<std::size_t>(destY) * static_cast<std::size_t>(painted.width)
               + static_cast<std::size_t>(destX))
                * 4U;
        const unsigned alpha = src[3];
        const unsigned remaining = dst[3] * (255U - alpha);
        const unsigned combined = alpha * 255U + remaining;
        for (int channel = 0; channel < 3; ++channel) {
          dst[channel] = static_cast<std::uint8_t>(
              (src[channel] * alpha * 255U + dst[channel] * remaining + combined / 2U) / combined
          );
        }
        dst[3] = static_cast<std::uint8_t>((combined + 127U) / 255U);
      }
    }
    return result;
  }

} // namespace capture
