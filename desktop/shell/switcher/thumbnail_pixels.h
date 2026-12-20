#pragma once

#include "render/core/rgba_image.h"

#include <cstdint>
#include <optional>
#include <span>

// Ranks the wl_shm formats a window thumbnail can be built from; 0 means unsupported.
int thumbnailFormatPreference(std::uint32_t format);

// Downscales a captured shm buffer to fit the bounds and turns it upright for `transform` (a wl_output transform).
std::optional<RgbaImage> makeWindowThumbnail(
    std::span<const std::uint8_t> pixels, int width, int height, std::uint32_t format, int maxWidth, int maxHeight,
    std::int32_t transform
);
