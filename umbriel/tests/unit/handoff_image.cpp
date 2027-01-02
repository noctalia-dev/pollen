#include "output/handoff_image.h"

#include "check.h"

#include <array>

namespace {
  struct Record {
    char connector[64];
    std::uint32_t width, height, pixel;
  };
} // namespace

UMBRIEL_TEST(handoffCropStaysInsideTexture) {
  const auto landscape = umbriel::handoffCrop(1000, 1000, 1920, 1080);
  CHECK_EQ(landscape.x, 0.0);
  CHECK_EQ(landscape.y, 218.75);
  CHECK_EQ(landscape.width, 1000.0);
  CHECK_EQ(landscape.height, 562.5);

  const auto portrait = umbriel::handoffCrop(1000, 1000, 1080, 1920);
  CHECK_EQ(portrait.x, 218.75);
  CHECK_EQ(portrait.y, 0.0);
  CHECK_EQ(portrait.width, 562.5);
  CHECK_EQ(portrait.height, 1000.0);
}

UMBRIEL_TEST(choosePublicWallpaperByConnector) {
  const std::array records{Record{"", 1, 1, 1}, Record{"DP-1", 1, 1, 2}};
  const auto bytes = std::as_bytes(std::span{records});
  CHECK(umbriel::handoffImage(bytes, "DP-1").pixels == &records[1].pixel);
  CHECK(umbriel::handoffImage(bytes, "DP-10").pixels == &records[0].pixel);
  CHECK(!umbriel::handoffImage(bytes.subspan(sizeof(Record)), "DP-10").pixels);
}

UMBRIEL_TEST(rejectTruncatedAndInvalidFrames) {
  Record entry{"DP-1", 1, 1, 1};
  const auto bytes = std::as_bytes(std::span{&entry, 1});
  for (std::size_t size = 0; size < bytes.size(); ++size) {
    CHECK(!umbriel::handoffImage(bytes.first(size), "DP-1").pixels);
  }
  entry.width = 0;
  CHECK(!umbriel::handoffImage(bytes, "DP-1").pixels);
  entry.width = UINT32_MAX;
  CHECK(!umbriel::handoffImage(bytes, "DP-1").pixels);
  entry.width = 1;
  std::memset(entry.connector, 'A', sizeof(entry.connector));
  CHECK(!umbriel::handoffImage(bytes, "DP-1").pixels);
}

int main() { return RUN_TESTS(); }
