#pragma once

#include "render/core/rgba_image.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

// Internal to the image codecs.
namespace codecs {

  // decodeRasterImage() before color conversion: `iccProfile` receives the embedded profile, if any, so a caller
  // that shrinks the image converts only the pixels it keeps.
  std::expected<RgbaImage, std::string> decodeRasterPixels(
      const std::uint8_t* data, std::size_t size, std::size_t maxPixels, std::vector<std::uint8_t>& iccProfile
  );

} // namespace codecs
