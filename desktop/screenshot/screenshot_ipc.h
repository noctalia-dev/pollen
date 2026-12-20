#pragma once

#include "screenshot/screenshot_service.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>

class ConfigService;
class IpcService;

namespace pollen::desktop::cli {
  struct ParsedArgs;
}

namespace screenshot::ipc {

  // Apply per-call flags to the [shell.screenshot] snapshot, then check it into a request.
  std::expected<screenshot::ScreenshotRequest, std::string> parseOptions(
      const pollen::desktop::cli::ParsedArgs& args, ShellConfig::ScreenshotConfig base,
      std::optional<std::string_view> callerCwd
  );

  // Binds screenshot-region/-fullscreen/-window/-annotate, annotate and color-pick to `service`.
  void registerIpc(IpcService& ipc, const ConfigService& configService, ScreenshotService& service);

} // namespace screenshot::ipc
