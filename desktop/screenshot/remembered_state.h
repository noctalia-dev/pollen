#pragma once

#include "screenshot/annotate/editor.h"
#include "screenshot/backdrop.h"
#include "screenshot/screen_capture_client.h"

#include <optional>
#include <string_view>

class ConfigService;

// Screenshot and annotator preferences remembered in the state file between sessions.
namespace screenshot {

  // Tool, fill, per-tool width and color, and toolbar positions per output.
  [[nodiscard]] annotate::AnnotationToolState loadAnnotationToolState(const ConfigService& config);
  void persistAnnotationToolState(ConfigService& config, std::string_view key, std::string_view value);

  [[nodiscard]] BackdropSettings loadBackdropSettings(const ConfigService& config);
  void persistBackdropSettings(ConfigService& config, const BackdropSettings& backdrop);

  // The last selected region in global logical coordinates; regions under 2x2 are not remembered.
  void rememberRegion(ConfigService& config, const Region& region);
  [[nodiscard]] std::optional<Region> loadRememberedRegion(const ConfigService& config);

} // namespace screenshot
