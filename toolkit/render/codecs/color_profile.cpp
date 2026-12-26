#include "render/codecs/color_profile.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <lcms2.h>
#include <memory>
#include <string_view>

namespace codecs {

  namespace {

    using Profile = std::unique_ptr<void, decltype(&cmsCloseProfile)>;
    using Transform = std::unique_ptr<void, decltype(&cmsDeleteTransform)>;

    // Most profiles describe sRGB itself; a coarse color grid tells without touching the image.
    bool changesColors(cmsHTRANSFORM transform) {
      constexpr unsigned kSteps = 16;
      std::vector<std::uint8_t> grid;
      grid.reserve(std::size_t{kSteps} * kSteps * kSteps * 4U);
      for (unsigned r = 0; r < kSteps; ++r) {
        for (unsigned g = 0; g < kSteps; ++g) {
          for (unsigned b = 0; b < kSteps; ++b) {
            grid.insert(
                grid.end(),
                {static_cast<std::uint8_t>(r * 17U), static_cast<std::uint8_t>(g * 17U),
                 static_cast<std::uint8_t>(b * 17U), std::uint8_t{255}}
            );
          }
        }
      }
      auto converted = grid;
      cmsDoTransform(transform, grid.data(), converted.data(), static_cast<cmsUInt32Number>(grid.size() / 4U));
      return !std::ranges::equal(grid, converted, [](std::uint8_t a, std::uint8_t b) {
        return std::abs(int{a} - int{b}) <= 1;
      });
    }

  } // namespace

  std::vector<std::uint8_t> jpegIccProfile(std::span<const std::uint8_t> data) {
    constexpr std::string_view kSignature("ICC_PROFILE\0", 12);
    constexpr std::size_t kHeader = kSignature.size() + 2; // sequence number, chunk count
    if (data.size() < 4 || data[0] != 0xFF || data[1] != 0xD8) {
      return {};
    }
    std::array<std::span<const std::uint8_t>, 256> chunks{};
    std::size_t count = 0;
    std::size_t pos = 2;
    while (pos + 4 <= data.size() && data[pos] == 0xFF) {
      const std::uint8_t marker = data[pos + 1];
      if (marker == 0xFF) { // fill byte
        ++pos;
        continue;
      }
      if (marker == 0xDA || marker == 0xD9) { // pixels follow
        break;
      }
      const std::size_t length = (static_cast<std::size_t>(data[pos + 2]) << 8U) | data[pos + 3];
      if (length < 2 || length > data.size() - pos - 2) {
        break;
      }
      const auto payload = data.subspan(pos + 4, length - 2);
      if (marker == 0xE2
          && payload.size() > kHeader
          && std::ranges::equal(payload.first(kSignature.size()), kSignature, {}, {}, [](char c) {
               return static_cast<std::uint8_t>(c);
             })) {
        chunks[payload[kSignature.size()]] = payload.subspan(kHeader);
        count = payload[kSignature.size() + 1];
      }
      pos += 2 + length;
    }

    std::vector<std::uint8_t> profile;
    for (std::size_t i = 1; i <= count; ++i) {
      if (chunks[i].empty()) {
        return {};
      }
      profile.insert(profile.end(), chunks[i].begin(), chunks[i].end());
    }
    return profile;
  }

  void convertToSrgb(std::vector<std::uint8_t>& rgba, std::span<const std::uint8_t> iccProfile) {
    if (iccProfile.empty() || iccProfile.size() > kMaxIccProfileBytes) {
      return;
    }
    const Profile source(
        cmsOpenProfileFromMem(iccProfile.data(), static_cast<cmsUInt32Number>(iccProfile.size())), &cmsCloseProfile
    );
    if (!source || cmsGetColorSpace(source.get()) != cmsSigRgbData) {
      return;
    }
    const Profile srgb(cmsCreate_sRGBProfile(), &cmsCloseProfile);
    const Transform transform(
        cmsCreateTransform(source.get(), TYPE_RGBA_8, srgb.get(), TYPE_RGBA_8, INTENT_PERCEPTUAL, cmsFLAGS_COPY_ALPHA),
        &cmsDeleteTransform
    );
    if (!transform || !changesColors(transform.get())) {
      return;
    }
    // lcms counts pixels in 32 bits.
    constexpr std::size_t kChunkBytes = std::size_t{1} << 28U;
    for (std::size_t offset = 0; offset < rgba.size(); offset += kChunkBytes) {
      auto* pixels = rgba.data() + offset;
      const std::size_t bytes = std::min(kChunkBytes, rgba.size() - offset);
      cmsDoTransform(transform.get(), pixels, pixels, static_cast<cmsUInt32Number>(bytes / 4U));
    }
  }

} // namespace codecs
