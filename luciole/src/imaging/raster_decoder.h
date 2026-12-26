#pragma once

#include "render/core/rgba_image.h"

#include <cstdint>
#include <expected>
#include <gio/gio.h>
#include <span>
#include <string>
#include <vector>

namespace luciole {
  // Reads a regular file of at most kMaxEncodedImageBytes.
  std::expected<std::vector<std::uint8_t>, std::string> readEncodedImageFile(const std::string& path);
  // Decodes raster bytes with the toolkit's codecs, scaled to fit `target`; SVG is rejected.
  std::expected<LoadedImageFile, std::string> decodeRasterImage(
      std::span<const std::uint8_t> bytes, int target, std::uint64_t maxPixels, GCancellable* cancellable = nullptr
  );
} // namespace luciole
