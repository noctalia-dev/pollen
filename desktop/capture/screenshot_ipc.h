#pragma once

#include "capture/screenshot_service.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>

class ConfigService;
class IpcService;

namespace pollen::desktop::cli {
  struct ParsedArgs;
}

namespace screenshot_ipc {

  // Apply per-call flags to the [shell.screenshot] snapshot.
  std::expected<capture::ScreenshotOutputOptions, std::string> parseOptions(
      const pollen::desktop::cli::ParsedArgs& args, capture::ScreenshotOutputOptions base,
      std::optional<std::string_view> callerCwd
  );

  // Binds screenshot-region/-fullscreen/-window/-annotate, annotate and color-pick to `service`.
  void registerIpc(IpcService& ipc, const ConfigService& configService, ScreenshotService& service);

} // namespace screenshot_ipc
