#include "shell/clipboard/clipboard_mime.h"

#include <algorithm>
#include <array>

namespace {

  // Per-entry limits are split by kind because the two have nothing in common:
  // a 4 MiB text item is pathological, while a full-screen grab of photographic
  // content on a 4K display lands around 20 MiB as ordinary PNG. mutter draws
  // the same distinction (MAX_TEXT_SIZE 4 MiB, MAX_IMAGE_SIZE 200 MiB).
  constexpr std::size_t kMaxTextEntryBytes = 4U * 1024U * 1024U;
  constexpr std::size_t kMaxImageEntryBytes = 32U * 1024U * 1024U;

  constexpr std::array kTextMimeTypes = {
      std::string_view{"text/plain;charset=utf-8"},
      std::string_view{"text/plain"},
      std::string_view{"UTF8_STRING"},
  };

  constexpr std::array kImageMimeTypes = {
      std::string_view{"image/png"},  std::string_view{"image/jpeg"}, std::string_view{"image/jxl"},
      std::string_view{"image/avif"}, std::string_view{"image/heic"}, std::string_view{"image/heif"},
  };

  constexpr std::array kPasswordHintMimeTypes = {
      std::string_view{"x-kde-passwordManagerHint"},
  };

} // namespace

namespace clipboard_mime {

  bool isText(std::string_view mimeType) { return std::ranges::contains(kTextMimeTypes, mimeType); }

  bool advertisesPasswordHint(const std::vector<std::string>& mimeTypes) {
    for (const std::string& advertised : mimeTypes) {
      for (const std::string_view hint : kPasswordHintMimeTypes) {
        if (advertised == hint) {
          return true;
        }
      }
    }
    return false;
  }

  std::string preferred(const std::vector<std::string>& offered) {
    const auto choose = [&offered](const auto& preferred) -> std::string {
      for (std::string_view mimeType : preferred) {
        const auto it = std::ranges::find(offered, mimeType);
        if (it != offered.end()) {
          return *it;
        }
      }
      return {};
    };

    if (std::string mimeType = choose(kTextMimeTypes); !mimeType.empty()) {
      return mimeType;
    }
    return choose(kImageMimeTypes);
  }

  std::vector<std::string> offeredFor(const std::string& dataMimeType) {
    std::vector<std::string> mimeTypes;
    mimeTypes.push_back(dataMimeType);
    if (isText(dataMimeType)) {
      if (!std::ranges::contains(mimeTypes, "text/plain;charset=utf-8")) {
        mimeTypes.emplace_back("text/plain;charset=utf-8");
      }
      if (!std::ranges::contains(mimeTypes, "text/plain")) {
        mimeTypes.emplace_back("text/plain");
      }
    }
    return mimeTypes;
  }

  std::size_t maxEntryBytes(std::string_view mimeType) {
    return isText(mimeType) ? kMaxTextEntryBytes : kMaxImageEntryBytes;
  }

  bool looksComplete(std::string_view mimeType, std::span<const std::uint8_t> data) {
    static constexpr std::array kPngTrailer =
        std::to_array<std::uint8_t>({0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82});
    static constexpr std::array kJpegTrailer = std::to_array<std::uint8_t>({0xFF, 0xD9});
    static constexpr std::array kGifTrailer = std::to_array<std::uint8_t>({0x3B});

    const auto endsWith = [&data](std::span<const std::uint8_t> trailer) {
      return data.size() >= trailer.size() && std::ranges::equal(data.last(trailer.size()), trailer);
    };

    if (mimeType == "image/png") {
      return endsWith(kPngTrailer);
    }
    if (mimeType == "image/jpeg" || mimeType == "image/jpg") {
      return endsWith(kJpegTrailer);
    }
    if (mimeType == "image/gif") {
      return endsWith(kGifTrailer);
    }

    // Everything else carries no end marker worth trusting (ISOBMFF images such as
    // HEIC and AVIF have no trailer); text in particular is still useful when partial.
    return true;
  }

  std::string_view imageFileExtension(std::string_view mimeType) {
    if (mimeType == "image/png") {
      return ".png";
    }
    if (mimeType == "image/jpeg" || mimeType == "image/jpg") {
      return ".jpg";
    }
    if (mimeType == "image/webp") {
      return ".webp";
    }
    if (mimeType == "image/jxl") {
      return ".jxl";
    }
    if (mimeType == "image/gif") {
      return ".gif";
    }
    if (mimeType == "image/bmp") {
      return ".bmp";
    }
    if (mimeType == "image/tiff") {
      return ".tiff";
    }
    if (mimeType == "image/svg+xml") {
      return ".svg";
    }
    if (mimeType == "image/avif") {
      return ".avif";
    }
    if (mimeType == "image/heic") {
      return ".heic";
    }
    if (mimeType == "image/heif") {
      return ".heif";
    }
    return ".img";
  }

} // namespace clipboard_mime
