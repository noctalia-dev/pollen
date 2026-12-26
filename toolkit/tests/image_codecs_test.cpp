#include "render/codecs/codecs.h"
#include "render/codecs/image_encoder.h"
#include "tests/test_check.h"

#include <array>
#include <cstdlib>
#include <lcms2.h>
#include <memory>
#include <string_view>
#include <vector>

namespace {

  using Bytes = std::vector<std::uint8_t>;

  Bytes profileBytes(cmsHPROFILE handle) {
    const std::unique_ptr<void, decltype(&cmsCloseProfile)> profile(handle, &cmsCloseProfile);
    cmsUInt32Number size = 0;
    TEST_CHECK(profile && cmsSaveProfileToMem(profile.get(), nullptr, &size));
    Bytes bytes(size);
    TEST_CHECK(cmsSaveProfileToMem(profile.get(), bytes.data(), &size));
    return bytes;
  }

  Bytes displayP3() {
    const cmsCIExyY white{0.3127, 0.3290, 1.0};
    const cmsCIExyYTRIPLE primaries{{0.680, 0.320, 1.0}, {0.265, 0.690, 1.0}, {0.150, 0.060, 1.0}};
    const std::array<cmsFloat64Number, 5> srgbCurve{2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045};
    cmsToneCurve* curve = cmsBuildParametricToneCurve(nullptr, 4, srgbCurve.data());
    cmsToneCurve* curves[] = {curve, curve, curve};
    auto bytes = profileBytes(cmsCreateRGBProfile(&white, &primaries, curves));
    cmsFreeToneCurve(curve);
    return bytes;
  }

  Bytes solidJpeg(int width, int height, std::array<std::uint8_t, 3> color) {
    Bytes rgba;
    for (int i = 0; i < width * height; ++i) {
      rgba.insert(rgba.end(), {color[0], color[1], color[2], 255});
    }
    return encodeJpeg(rgba.data(), width, height, 100);
  }

  void insertSegment(Bytes& jpeg, std::uint8_t marker, const Bytes& payload) {
    const std::size_t length = payload.size() + 2;
    Bytes segment{0xFF, marker, static_cast<std::uint8_t>(length >> 8U), static_cast<std::uint8_t>(length)};
    segment.insert(segment.end(), payload.begin(), payload.end());
    jpeg.insert(jpeg.begin() + 2, segment.begin(), segment.end());
  }

  // Splits the profile in two chunks; `parts` selects which are written.
  Bytes withProfile(Bytes jpeg, const Bytes& profile, unsigned parts = 0b11) {
    const auto middle = profile.begin() + static_cast<std::ptrdiff_t>(profile.size() / 2);
    for (std::uint8_t part = 1; part <= 2; ++part) {
      if ((parts & part) == 0) {
        continue;
      }
      Bytes payload{'I', 'C', 'C', '_', 'P', 'R', 'O', 'F', 'I', 'L', 'E', 0, part, 2};
      payload.insert(payload.end(), part == 1 ? profile.begin() : middle, part == 1 ? middle : profile.end());
      insertSegment(jpeg, 0xE2, payload);
    }
    return jpeg;
  }

  bool isColor(const std::expected<RgbaImage, std::string>& image, std::array<int, 3> color) {
    TEST_CHECK(image.has_value());
    for (std::size_t i = 0; i < image->rgba.size(); ++i) {
      const int expected = i % 4 == 3 ? 255 : color[i % 4];
      if (std::abs(int{image->rgba[i]} - expected) > 3) {
        return false;
      }
    }
    return true;
  }

  void testColorProfiles() {
    const auto plain = solidJpeg(16, 8, {128, 200, 100});
    const auto decode = [](const Bytes& bytes) { return codecs::decodeRasterImage(bytes.data(), bytes.size()); };
    const auto p3 = displayP3();
    TEST_CHECK(isColor(decode(plain), {128, 200, 100}));
    TEST_CHECK(isColor(decode(withProfile(plain, p3)), {103, 202, 85}));
    TEST_CHECK(isColor(decode(withProfile(plain, profileBytes(cmsCreate_sRGBProfile()))), {128, 200, 100}));
    // Incomplete and garbage profiles leave the picture as it is.
    TEST_CHECK(isColor(decode(withProfile(plain, p3, 0b01)), {128, 200, 100}));
    TEST_CHECK(isColor(decode(withProfile(plain, Bytes(200, 7))), {128, 200, 100}));

    const auto resized = codecs::loadRasterImage(withProfile(plain, p3), 8);
    TEST_CHECK(resized && resized->width == 8 && resized->height == 4 && resized->sourceWidth == 16);
    TEST_CHECK(std::abs(int{resized->rgba[0]} - 103) <= 3);
  }

  // An oversized profile is skipped without losing the picture.
  void testOversizedProfile() {
    Bytes rgba;
    for (int i = 0; i < 16 * 8; ++i) {
      rgba.insert(rgba.end(), {128, 200, 100, 255});
    }
    const auto withIccp = [&](Bytes profile) {
      const auto plain = encodeWebp(rgba.data(), 16, 8, 100);
      profile.resize((profile.size() + 1U) & ~std::size_t{1});
      const auto put32 = [](Bytes& out, std::size_t value) {
        for (unsigned shift = 0; shift < 32; shift += 8) {
          out.push_back(static_cast<std::uint8_t>(value >> shift));
        }
      };
      Bytes file{'R', 'I', 'F', 'F'};
      put32(file, 4 + 18 + 8 + profile.size() + plain.size() - 12);
      file.insert(file.end(), {'W', 'E', 'B', 'P', 'V', 'P', '8', 'X', 10, 0, 0, 0, 0x20, 0, 0, 0, 15, 0, 0, 7, 0, 0});
      file.insert(file.end(), {'I', 'C', 'C', 'P'});
      put32(file, profile.size());
      file.insert(file.end(), profile.begin(), profile.end());
      file.insert(file.end(), plain.begin() + 12, plain.end());
      return codecs::decodeRasterImage(file.data(), file.size());
    };
    auto profile = displayP3();
    TEST_CHECK(isColor(withIccp(profile), {103, 202, 85}));
    profile.resize(std::size_t{1} << 24U); // still a readable profile, one byte over the limit
    TEST_CHECK(isColor(withIccp(profile), {128, 200, 100}));
  }

  // Wuffs converts JPEG rows in strips of 672 pixels; every strip width must keep the channel order.
  void testJpegChannelOrder() {
    for (const int width : {1, 16, 31, 32, 33, 672, 680, 1345}) {
      const auto jpeg = solidJpeg(width, 8, {128, 200, 100});
      TEST_CHECK(isColor(codecs::decodeRasterImage(jpeg.data(), jpeg.size()), {128, 200, 100}));
    }
  }

  void testImageInfo() {
    auto jpeg = solidJpeg(16, 8, {10, 20, 30});
    insertSegment(jpeg, 0xE1, {'E',  'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0,
                               0x12, 1,   3,   0,   1, 0, 0,   0,   6,  0, 0, 0, 0, 0, 0, 0});
    const auto decoded = codecs::decodeRasterImage(jpeg.data(), jpeg.size());
    TEST_CHECK(decoded && decoded->width == 8 && decoded->height == 16);
    const auto info = codecs::readImageInfo(jpeg);
    TEST_CHECK(info && info->format == "JPEG" && info->width == 16 && info->height == 8);
    // The size comes from the header: no pixel data is needed.
    const Bytes rgba(std::size_t{16} * 8 * 4, 255);
    const auto png = encodePng(rgba.data(), 16, 8);
    TEST_CHECK(codecs::readImageInfo(std::span(png).first(48)).transform([](const auto& header) {
      return header.format == "PNG" && header.width == 16 && header.height == 8;
    }) == true);
    const auto webp = encodeWebp(rgba.data(), 16, 8, 100);
    const auto jxl = encodeJxl(rgba.data(), 16, 8, 100);
    TEST_CHECK(codecs::readImageInfo(webp)->format == "WEBP" && codecs::readImageInfo(webp)->width == 16);
    TEST_CHECK(codecs::readImageInfo(jxl)->format == "JXL" && codecs::readImageInfo(jxl)->height == 8);
    TEST_CHECK(!codecs::readImageInfo({}) && !codecs::readImageInfo(Bytes(64, 'x')));
  }

  void testTruncatedJpeg() {
    constexpr int kSide = 128;
    Bytes rgba;
    std::uint32_t noise = 1;
    for (int i = 0; i < kSide * kSide; ++i) {
      noise = noise * 1664525U + 1013904223U;
      rgba.insert(rgba.end(), {static_cast<std::uint8_t>(128U + (noise >> 25U)), 200, 200, 255});
    }
    auto jpeg = encodeJpeg(rgba.data(), kSide, kSide, 90);
    jpeg.resize(jpeg.size() / 2);
    const auto partial = codecs::decodeRasterImage(jpeg.data(), jpeg.size());
    TEST_CHECK(partial && partial->width == kSide && partial->height == kSide);
    TEST_CHECK(partial->rgba[0] > 100 && partial->rgba[3] == 255);
    // Without any pixel data there is nothing to show.
    TEST_CHECK(!codecs::decodeRasterImage(jpeg.data(), 100));
  }

} // namespace

int main() {
  testColorProfiles();
  testOversizedProfile();
  testJpegChannelOrder();
  testImageInfo();
  testTruncatedJpeg();
  return 0;
}
