#include "screenshot/file_naming.h"

#include "time/time_format.h"
#include "util/file_utils.h"

#include <algorithm>
#include <chrono>

namespace screenshot {

  namespace {

    std::string_view defaultFilenamePattern() { return "screenshot_%Y%m%d_%H%M%S"; }
  } // namespace

  std::string_view screenshotExtension(ScreenshotFormat format) {
    switch (format) {
    case ScreenshotFormat::Png:
      return ".png";
    case ScreenshotFormat::Jpeg:
      return ".jpg";
    case ScreenshotFormat::Webp:
      return ".webp";
    case ScreenshotFormat::Jxl:
      return ".jxl";
    }
    return ".png";
  }

  std::string
  formatFilenameStem(std::string_view pattern, const std::string& labelBase, int suffix, bool appendModeSuffix) {
    const auto now = std::chrono::system_clock::now();
    const auto unixSeconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const std::string_view resolvedPattern = pattern.empty() ? defaultFilenamePattern() : pattern;
    std::string stem = formatLocalUnixTime(unixSeconds, resolvedPattern);
    if (stem.empty()) {
      stem = "screenshot";
    }

    if (suffix > 0) {
      stem += '-';
      stem += std::to_string(suffix);
    }
    if (appendModeSuffix && labelBase != "screenshot") {
      stem += '-';
      stem += labelBase;
    }
    return stem;
  }

  std::filesystem::path outputDirectory(const DeliveryOptions& options) {
    if (options.directory.empty()) {
      return FileUtils::defaultPicturesDirectory();
    }
    return FileUtils::expandUserPath(options.directory);
  }

  std::filesystem::path freeScreenshotPath(
      const DeliveryOptions& options, const std::string& labelBase, int suffix,
      const std::function<bool(const std::filesystem::path&)>& taken
  ) {
    const auto dir = outputDirectory(options);
    const std::string_view extension = screenshotExtension(options.format);
    for (int attempt = std::max(0, suffix); attempt <= kMaxCollisionSuffix; ++attempt) {
      std::string filename = formatFilenameStem(options.filenamePattern, labelBase, attempt, options.appendModeSuffix);
      filename.append(extension);
      std::filesystem::path path = dir / filename;
      std::error_code ec;
      if (!taken(path) && !std::filesystem::exists(path, ec)) {
        return path;
      }
    }
    std::string filename =
        formatFilenameStem(options.filenamePattern, labelBase, kMaxCollisionSuffix, options.appendModeSuffix);
    filename.append(extension);
    return dir / filename;
  }

  const char* fileLabel(ScreenCaptureClient::Kind kind) {
    using Kind = ScreenCaptureClient::Kind;
    switch (kind) {
    case Kind::PickOutput:
    case Kind::PickColor:
    case Kind::Outputs:
    case Kind::Output:
      break;
    case Kind::Desktop:
      return "desktop";
    case Kind::Window:
      return "window";
    case Kind::Region:
      return "region";
    }
    return "screenshot";
  }

} // namespace screenshot
