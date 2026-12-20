#pragma once

#include "capture/screenshot_service.h"

#include <expected>
#include <optional>
#include <string>
#include <string_view>

class ConfigService;
class IpcService;

namespace noctalia::cli {
  struct Command;
}

struct ScreenshotIpcRequest {
  capture::ScreenshotOutputOptions options;
  std::string target; // screenshot-fullscreen target / annotate path; empty when omitted
};

// Applies `noctalia msg <command>` flags on top of `base` (the [shell.screenshot] snapshot).
// The error string is the complete IPC response: an "error: ...\n" line, or the help text.
std::expected<ScreenshotIpcRequest, std::string> parseScreenshotIpcRequest(
    const noctalia::cli::Command& command, std::string_view args, capture::ScreenshotOutputOptions base,
    std::optional<std::string_view> callerCwd
);

namespace screenshot_ipc {

  // Binds screenshot-region/-fullscreen/-window/-annotate, annotate and color-pick to `service`.
  void registerIpc(IpcService& ipc, const ConfigService& configService, ScreenshotService& service);

} // namespace screenshot_ipc
