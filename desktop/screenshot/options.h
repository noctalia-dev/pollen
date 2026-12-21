#pragma once

#include "config/config_types.h"
#include "screenshot/backdrop.h"

#include <cstdint>
#include <optional>
#include <string>

namespace screenshot {

  // How to capture.
  struct CaptureOptions {
    bool freezeScreen = false;
    bool confirmRegion = false;
    bool rememberLastRegion = false;
    ScreenshotRegionModifier regionModifier = ScreenshotRegionModifier::None;
    float regionBorderWidth = 2.0F;
    float regionDimOpacity = 0.65F;
    bool showRegionHint = true;
    bool showRegionDimensions = true;
    bool showCursor = false;
    // Open the annotation editor on the result instead of delivering it directly.
    bool annotate = false;
    // Deliver directly when the region confirm bar forced Copy or Save, even with annotate on.
    bool skipAnnotateOnCopySave = false;

    bool operator==(const CaptureOptions&) const = default;
  };

  // Where the finished image goes.
  struct DeliveryOptions {
    bool saveToFile = true;
    bool copyToClipboard = false;
    bool pipeToCommand = false;
    std::string pipeCommand;
    std::string directory;
    std::string filenamePattern;
    bool appendModeSuffix = true;
    ScreenshotFormat format = ScreenshotFormat::Png;
    std::int32_t quality = 90;
    // Set from the annotation editor's backdrop panel; applied to the final image just before encoding.
    std::optional<Backdrop> backdrop;

    bool operator==(const DeliveryOptions&) const = default;
  };

  struct ScreenshotRequest {
    CaptureOptions capture;
    DeliveryOptions delivery;

    bool operator==(const ScreenshotRequest&) const = default;
  };

  [[nodiscard]] ScreenshotRequest screenshotRequest(const ShellConfig::ScreenshotConfig& config);
  // The [shell.screenshot] settings as a request.
  [[nodiscard]] ScreenshotRequest screenshotRequest(const Config& config);
  [[nodiscard]] bool hasAnyOutput(const DeliveryOptions& options);
  [[nodiscard]] bool needsScreenshotPath(const DeliveryOptions& options);

} // namespace screenshot
