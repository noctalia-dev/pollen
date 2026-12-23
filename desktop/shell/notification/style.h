#pragma once

#include <cstdint>
#include <string_view>

struct Config;
struct NotificationConfig;

// The configured screen position, for example "top_right".
std::string_view toastPosition(const NotificationConfig& notification);

// Dimensions the toast stack, its surfaces and its cards share, with the UI scale applied.
struct ToastStyle {
  // Side a card grows out of when it appears.
  enum class Reveal { FromLeft, FromRight, FromTop, FromBottom };

  explicit ToastStyle(const Config& config);

  // Bottom edge of the area cards may cover on a surface.
  float layoutBottom(float surfaceHeight) const;
  std::uint32_t surfaceWidth() const;
  // Used while the output size is unknown.
  std::uint32_t fallbackSurfaceHeight() const;
  float maxCardHeight() const;

  float scale = 1.0F;
  float cardWidth = 0.0F;
  float gap = 0.0F;
  // Distance to the screen edge: margin outside the surface plus padding inside it for the reveal.
  std::int32_t sideMargin = 0;
  float sidePadding = 0.0F;
  bool fromBottom = false;
  Reveal reveal = Reveal::FromRight;
};
