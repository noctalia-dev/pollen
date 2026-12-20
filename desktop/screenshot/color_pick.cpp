#include "screenshot/color_pick.h"

#include "core/log.h"
#include "i18n/i18n.h"
#include "notification/notification_manager.h"
#include "render/core/color.h"
#include "shell/wayland/clipboard_service.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace {

  constexpr Logger kLog("screenshot");

  NotificationImageData colorDiscImage(const Color& color) {
    constexpr int kSize = 64;
    constexpr float kCenter = static_cast<float>(kSize) * 0.5F;
    constexpr float kRadius = kCenter - 1.0F;
    constexpr float kRingWidth = 2.0F;
    constexpr float kRingMix = 0.35F;

    const std::array<float, 3> fill{color.r * 255.0F, color.g * 255.0F, color.b * 255.0F};
    // readableTextColorForBackground is opaque black or white, so its red channel picks the ring's direction.
    const float ringTarget = readableTextColorForBackground(color).r * 255.0F;

    NotificationImageData image{
        .width = kSize,
        .height = kSize,
        .rowStride = kSize * 4,
        .hasAlpha = true,
        .bitsPerSample = 8,
        .channels = 4,
    };
    image.data.resize(static_cast<std::size_t>(kSize) * kSize * 4U);
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        const float dx = static_cast<float>(x) + 0.5F - kCenter;
        const float dy = static_cast<float>(y) + 0.5F - kCenter;
        const float distance = std::sqrt((dx * dx) + (dy * dy));
        const float coverage = std::clamp(kRadius - distance + 0.5F, 0.0F, 1.0F);
        const float ring = std::clamp(distance - (kRadius - kRingWidth) + 0.5F, 0.0F, 1.0F) * kRingMix;
        auto* out = image.data.data() + ((static_cast<std::size_t>(y) * kSize) + static_cast<std::size_t>(x)) * 4U;
        for (std::size_t c = 0; c < fill.size(); ++c) {
          out[c] = static_cast<std::uint8_t>(std::lround(fill[c] + ((ringTarget - fill[c]) * ring)));
        }
        out[3] = static_cast<std::uint8_t>(std::lround(coverage * 255.0F));
      }
    }
    return image;
  }

} // namespace

namespace screenshot {

  void deliverPickedColor(std::uint32_t rgb, NotificationManager& notifications, ClipboardService* clipboard) {
    const auto color = rgbHex(rgb);
    std::string hex = formatRgbHex(color);
    if (clipboard == nullptr || !clipboard->isAvailable() || !clipboard->copyText(hex)) {
      kLog.warn("color pick clipboard copy failed");
      // The body still carries the value so the pick is not lost.
      notifications.addInternal(
          "Pollen Desktop", i18n::tr("bar.color-picker.copy-failed"), std::move(hex), Urgency::Critical,
          kDefaultNotificationTimeout, std::nullopt, colorDiscImage(color)
      );
      return;
    }
    notifications.addInternal(
        "Pollen Desktop", i18n::tr("bar.color-picker.copied"), std::move(hex), Urgency::Low,
        kDefaultNotificationTimeout, std::nullopt, colorDiscImage(color)
    );
  }

} // namespace screenshot
