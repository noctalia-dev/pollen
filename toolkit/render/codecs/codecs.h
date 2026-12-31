#pragma once

#include "render/core/rgba_image.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

// Image codecs: Wuffs (PNG, JPEG, GIF, BMP, ...), ICO, WebP, JPEG XL, SVG through librsvg, and HEIF/AVIF
// through a runtime-loaded libheif. Everything here is thread safe. Pixels come out in sRGB: embedded ICC
// profiles are applied.
namespace codecs {

  // Decodes an encoded image held in memory, applying the container's orientation. A JPEG that ends early keeps
  // the part that decoded. maxPixels > 0 rejects images whose declared width * height exceeds it before
  // allocating pixels.
  std::expected<RgbaImage, std::string>
  decodeRasterImage(const std::uint8_t* data, std::size_t size, std::size_t maxPixels = 0);

  // As decodeRasterImage(), then optionally crops to a centered square; targetSize > 0 bounds the longer edge.
  std::expected<LoadedImageFile, std::string> loadRasterImage(
      std::span<const std::uint8_t> data, int targetSize, bool centerSquareCrop = false, std::size_t maxPixels = 0
  );

  // Loads an image file or `data:` URI, including SVG, with loadRasterImage()'s sizing.
  std::expected<LoadedImageFile, std::string>
  loadImageFile(const std::string& path, int targetSize = 0, bool centerSquareCrop = false);

  struct ImageInfo {
    std::string format; // display name, such as "JPEG"
    int width = 0;
    int height = 0;
  };

  // Reads a raster image's format and size from its header without decoding pixels. The size is as stored, before
  // exifOrientation() applies; JPEG XL and HEIF/AVIF report the already oriented size.
  std::expected<ImageInfo, std::string> readImageInfo(std::span<const std::uint8_t> bytes);

  struct DecodedRasterFrame {
    std::vector<std::uint8_t> rgba; // canvas-size, RGBA8 non-premul
    std::uint32_t durationMs = 0;
  };

  struct DecodedRasterAnimation {
    int width = 0;
    int height = 0;
    std::vector<DecodedRasterFrame> frames;
    bool truncated = false; // hit cap; later frames omitted
  };

  // Decode an animated GIF into RGBA frames with composited disposal/blend.
  // `maxFrames` and `maxRgbaBytes` cap the resident decoded size; on overrun the
  // returned `truncated` flag is set and the partial frames are returned (caller
  // may fall back to first-frame-only display).
  std::expected<DecodedRasterAnimation, std::string>
  decodeAnimatedGif(const std::uint8_t* data, std::size_t size, int maxFrames, std::size_t maxRgbaBytes);

} // namespace codecs
