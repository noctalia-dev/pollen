#pragma once

#include "render/core/rgba_image.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <utility>
#include <vector>

// Internal to the image codecs.
namespace codecs {

  // True when maxPixels > 0 and width * height exceeds it (overflow safe).
  inline bool exceedsMaxPixels(std::uint64_t width, std::uint64_t height, std::size_t maxPixels) {
    return maxPixels > 0 && height != 0 && width > maxPixels / height;
  }

  // Returns true if the buffer is an ISOBMFF file whose `ftyp` box names a HEIF or AVIF brand.
  bool isHeifContainer(const std::uint8_t* data, std::size_t size);

  // Decodes the primary image of a HEIF/AVIF file to straight-alpha RGBA8 with the container's
  // rotation/mirror/crop transforms applied. libheif is loaded with dlopen on first use and is not
  // a build or link dependency; when it is missing the call fails with a descriptive error.
  // maxPixels > 0 rejects images whose declared width * height exceeds it before decoding. `iccProfile` receives
  // the embedded ICC profile, if any.
  // shortcut: colors described only by an nclx box stay unconverted, build a profile from it if such files matter.
  std::expected<RgbaImage, std::string>
  decodeHeif(const std::uint8_t* data, std::size_t size, std::size_t maxPixels, std::vector<std::uint8_t>& iccProfile);

  // Width and height of the primary image, transforms applied, without decoding it.
  std::expected<std::pair<int, int>, std::string> readHeifSize(const std::uint8_t* data, std::size_t size);

} // namespace codecs
