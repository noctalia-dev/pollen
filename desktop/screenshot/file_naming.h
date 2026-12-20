#pragma once

#include "config/config_types.h"
#include "screenshot/options.h"
#include "screenshot/screen_capture_client.h"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace screenshot {

  inline constexpr int kMaxCollisionSuffix = 10000;

  [[nodiscard]] std::string_view screenshotExtension(ScreenshotFormat format);
  [[nodiscard]] std::string
  formatFilenameStem(std::string_view pattern, const std::string& labelBase, int suffix, bool appendModeSuffix);
  [[nodiscard]] std::filesystem::path outputDirectory(const DeliveryOptions& options);
  // The first name for `labelBase` in the output directory, from `suffix` on, that is not `taken` and does
  // not exist yet; the last candidate when every suffix is in use.
  [[nodiscard]] std::filesystem::path freeScreenshotPath(
      const DeliveryOptions& options, const std::string& labelBase, int suffix,
      const std::function<bool(const std::filesystem::path&)>& taken
  );
  [[nodiscard]] const char* fileLabel(ScreenCaptureClient::Kind kind);

} // namespace screenshot
