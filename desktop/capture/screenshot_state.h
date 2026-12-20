#pragma once

#include "capture/annotation_overlay.h"
#include "capture/screencopy_capture.h"
#include "capture/screenshot_backdrop.h"

#include <optional>
#include <string_view>

class ConfigService;

// Screenshot and annotator preferences remembered in the state file between sessions.
namespace capture {

  // Tool, fill, per-tool width and color, and toolbar positions per output.
  [[nodiscard]] AnnotationToolState loadAnnotationToolState(const ConfigService& config);
  void persistAnnotationToolState(ConfigService& config, std::string_view key, std::string_view value);

  [[nodiscard]] ScreenshotBackdropSettings loadScreenshotBackdrop(const ConfigService& config);
  void persistScreenshotBackdrop(ConfigService& config, const ScreenshotBackdropSettings& backdrop);

  // The last selected region in global logical coordinates; regions under 2x2 are not remembered.
  void rememberRegion(ConfigService& config, const LogicalRect& region);
  [[nodiscard]] std::optional<LogicalRect> loadRememberedRegion(const ConfigService& config);

} // namespace capture
