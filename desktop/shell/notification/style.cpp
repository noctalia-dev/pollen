#include "shell/notification/style.h"

#include "config/config_types.h"
#include "shell/surface/edge_inset.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>

namespace {

  constexpr float kGap = Style::spaceSm;
  constexpr float kPaddingX = Style::spaceMd;
  constexpr float kPaddingBottom = Style::spaceMd;
  constexpr int kFallbackVisibleCards = 5;
  constexpr int kMaxCardHeight = 320;

  ToastStyle::Reveal revealForPosition(std::string_view position) {
    if (position.ends_with("_left")) {
      return ToastStyle::Reveal::FromLeft;
    }
    if (position.ends_with("_right")) {
      return ToastStyle::Reveal::FromRight;
    }
    if (position.starts_with("bottom_")) {
      return ToastStyle::Reveal::FromBottom;
    }
    return ToastStyle::Reveal::FromTop;
  }

} // namespace

std::string_view toastPosition(const NotificationConfig& notification) {
  return notification.position.empty() ? std::string_view("top_right") : std::string_view(notification.position);
}

ToastStyle::ToastStyle(const Config& config)
    : scale(std::max(0.1F, config.accessibility.uiScale * config.notification.scale)),
      cardWidth(static_cast<float>(config.notification.width) * scale), gap(kGap * scale) {
  const std::string_view position = toastPosition(config.notification);
  const auto inset = shell::surface_edge_inset::resolve(config.notification.offsetX, kPaddingX * scale);
  sideMargin = inset.layerMargin;
  sidePadding = inset.innerPadding;
  fromBottom = position.starts_with("bottom_");
  reveal = revealForPosition(position);
}

float ToastStyle::layoutBottom(float surfaceHeight) const {
  return std::max(0.0F, surfaceHeight - (fromBottom ? 0.0F : kPaddingBottom * scale));
}

std::uint32_t ToastStyle::surfaceWidth() const {
  return static_cast<std::uint32_t>(std::max(1, static_cast<int>(std::ceil(cardWidth + sidePadding * 2.0F))));
}

std::uint32_t ToastStyle::fallbackSurfaceHeight() const {
  const float totalHeight =
      maxCardHeight() * kFallbackVisibleCards + gap * (kFallbackVisibleCards - 1) + kPaddingBottom * scale;
  return static_cast<std::uint32_t>(std::max(1, static_cast<int>(std::ceil(totalHeight))));
}

float ToastStyle::maxCardHeight() const { return static_cast<float>(kMaxCardHeight) * scale; }
