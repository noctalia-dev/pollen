#include "capture/screenshot_ipc.h"

#include "cli/help.h"
#include "cli/parse.h"
#include "cli/schema.h"
#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "config/schema/ranges.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "shell/panel/panel_manager.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <charconv>

namespace {

  std::optional<std::int32_t> parseScreenshotQuality(std::string_view text) {
    std::int32_t value = 0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    const auto& range = noctalia::config::schema::kScreenshotQualityRange;
    if (result.ec != std::errc{} || result.ptr != end || value < *range.min || value > *range.max) {
      return std::nullopt;
    }
    return value;
  }

  std::optional<std::string_view> callerCwdOf(const IpcService& ipc) {
    const auto& cwd = ipc.callerCwd();
    return cwd.has_value() ? std::optional<std::string_view>{*cwd} : std::nullopt;
  }

  struct ScreenshotBoolFlag {
    std::string_view on;
    std::string_view off;
    bool ScreenshotService::OutputOptions::* field;
  };

  constexpr std::array kScreenshotBoolFlags{
      ScreenshotBoolFlag{"--save-to-file", "--no-save-to-file", &ScreenshotService::OutputOptions::saveToFile},
      ScreenshotBoolFlag{
          "--copy-to-clipboard", "--no-copy-to-clipboard", &ScreenshotService::OutputOptions::copyToClipboard
      },
      ScreenshotBoolFlag{"--pipe-to-command", "--no-pipe-to-command", &ScreenshotService::OutputOptions::pipeToCommand},
      ScreenshotBoolFlag{"--freeze-screen", "--no-freeze-screen", &ScreenshotService::OutputOptions::freezeScreen},
      ScreenshotBoolFlag{"--confirm-region", "--no-confirm-region", &ScreenshotService::OutputOptions::confirmRegion},
      ScreenshotBoolFlag{
          "--remember-last-region", "--no-remember-last-region", &ScreenshotService::OutputOptions::rememberLastRegion
      },
      ScreenshotBoolFlag{"--show-cursor", "--no-show-cursor", &ScreenshotService::OutputOptions::showCursor},
      ScreenshotBoolFlag{"--annotate", "--no-annotate", &ScreenshotService::OutputOptions::annotate},
      ScreenshotBoolFlag{
          "--skip-annotate-on-copy-save", "--no-skip-annotate-on-copy-save",
          &ScreenshotService::OutputOptions::skipAnnotateOnCopySave
      },
      ScreenshotBoolFlag{
          "--append-mode-suffix", "--no-append-mode-suffix", &ScreenshotService::OutputOptions::appendModeSuffix
      },
  };

} // namespace

std::expected<ScreenshotIpcRequest, std::string> parseScreenshotIpcRequest(
    const noctalia::cli::Command& command, std::string_view args, ScreenshotService::OutputOptions base,
    std::optional<std::string_view> callerCwd
) {
  auto tokens = StringUtils::splitShellWords(args);
  if (!tokens) {
    return std::unexpected("error: unterminated quote in arguments\n");
  }
  // ParsedArgs holds views into `tokens`, which therefore outlives it.
  std::vector<char*> pointers;
  pointers.reserve(tokens->size());
  for (std::string& token : *tokens) {
    pointers.push_back(token.data());
  }
  const auto parsed = noctalia::cli::parseArgs(command, pointers);
  if (!parsed) {
    return std::unexpected(parsed.error() + "\n");
  }
  if (parsed->helpRequested) {
    return std::unexpected(noctalia::cli::renderHelp(command, "noctalia msg " + std::string(command.name)));
  }

  for (const ScreenshotBoolFlag& flag : kScreenshotBoolFlags) {
    const bool on = parsed->has(flag.on);
    const bool off = parsed->has(flag.off);
    if (on && off) {
      return std::unexpected(std::format("error: {} and {} cannot be combined\n", flag.on, flag.off));
    }
    if (on || off) {
      base.*flag.field = on;
    }
  }
  if (parsed->has("--pipe-command")) {
    base.pipeCommand = parsed->value("--pipe-command");
  }
  if (parsed->has("--filename-pattern")) {
    base.filenamePattern = parsed->value("--filename-pattern");
  }
  if (parsed->has("--directory")) {
    const std::string_view directory = parsed->value("--directory");
    base.directory = directory.empty() ? std::string() : FileUtils::resolvePath(directory, callerCwd).string();
  }
  if (parsed->has("--format")) {
    const std::string_view format = parsed->value("--format");
    const auto value = enumFromKey(kScreenshotFormats, format);
    if (!value) {
      return std::unexpected(std::format("error: invalid value '{}' for --format\n", format));
    }
    base.format = *value;
  }
  if (parsed->has("--quality")) {
    const std::string_view quality = parsed->value("--quality");
    const auto value = parseScreenshotQuality(quality);
    if (!value) {
      return std::unexpected(std::format("error: invalid value '{}' for --quality (expected 1 to 100)\n", quality));
    }
    base.quality = *value;
  }

  return ScreenshotIpcRequest{.options = std::move(base), .target = parsed->joinedRemaining};
}

namespace screenshot_ipc {

  void registerIpc(IpcService& ipc, const ConfigService& configService, ScreenshotService& service) {
    ipc.bind(
        noctalia::cli::msg::screenshotRegion, [&service, &ipc, &configService](const std::string& args) -> std::string {
          auto request = parseScreenshotIpcRequest(
              noctalia::cli::msg::screenshotRegion, args,
              ScreenshotService::outputOptionsFromConfig(configService.config()), callerCwdOf(ipc)
          );
          if (!request) {
            return request.error();
          }
          if (!service.available()) {
            return "error: screen capture is not available on this compositor\n";
          }
          if (service.overlayBusy()) {
            return "error: a screenshot overlay is already active\n";
          }
          auto* renderContext = PanelManager::instance().renderContext();
          if (renderContext == nullptr) {
            return "error: render context unavailable\n";
          }
          service.beginRegionCapture(*renderContext, request->options);
          return "ok\n";
        }
    );

    ipc.bind(
        noctalia::cli::msg::screenshotFullscreen,
        [&service, &ipc, &configService](const std::string& args) -> std::string {
          auto request = parseScreenshotIpcRequest(
              noctalia::cli::msg::screenshotFullscreen, args,
              ScreenshotService::outputOptionsFromConfig(configService.config()), callerCwdOf(ipc)
          );
          if (!request) {
            return request.error();
          }
          if (!service.available()) {
            return "error: screen capture is not available on this compositor\n";
          }
          if (service.overlayBusy()) {
            return "error: a screenshot overlay is already active\n";
          }
          const std::string error = service.captureFullscreenTarget(request->target, request->options);
          return error.empty() ? "ok\n" : error;
        }
    );

    ipc.bind(
        noctalia::cli::msg::screenshotAnnotate,
        [&service, &ipc, &configService](const std::string& args) -> std::string {
          auto request = parseScreenshotIpcRequest(
              noctalia::cli::msg::screenshotAnnotate, args,
              ScreenshotService::outputOptionsFromConfig(configService.config()), callerCwdOf(ipc)
          );
          if (!request) {
            return request.error();
          }
          if (!service.available()) {
            return "error: screen capture is not available on this compositor\n";
          }
          if (service.overlayBusy()) {
            return "error: a screenshot overlay is already active\n";
          }
          auto* renderContext = PanelManager::instance().renderContext();
          if (renderContext == nullptr) {
            return "error: render context unavailable\n";
          }
          service.beginAnnotation(*renderContext, request->options, true);
          return "ok\n";
        }
    );

    ipc.bind(
        noctalia::cli::msg::screenshotWindow, [&service, &ipc, &configService](const std::string& args) -> std::string {
          auto request = parseScreenshotIpcRequest(
              noctalia::cli::msg::screenshotWindow, args,
              ScreenshotService::outputOptionsFromConfig(configService.config()), callerCwdOf(ipc)
          );
          if (!request) {
            return request.error();
          }
          const std::string error = service.captureFocusedWindow(request->options);
          return error.empty() ? "ok\n" : error;
        }
    );

    // The live annotator draws over running apps, so it opens without screencopy;
    // only its Freeze action needs capture support. With a path it edits that image instead.
    ipc.bind(noctalia::cli::msg::annotate, [&service, &ipc, &configService](const std::string& args) -> std::string {
      auto request = parseScreenshotIpcRequest(
          noctalia::cli::msg::annotate, args, ScreenshotService::outputOptionsFromConfig(configService.config()),
          callerCwdOf(ipc)
      );
      if (!request) {
        return request.error();
      }
      if (service.overlayBusy()) {
        return "error: a screenshot overlay is already active\n";
      }
      auto* renderContext = PanelManager::instance().renderContext();
      if (renderContext == nullptr) {
        return "error: render context unavailable\n";
      }
      const auto& options = request->options;
      const std::string& path = request->target;
      if (path.empty()) {
        service.beginAnnotation(*renderContext, options, false);
        return "ok\n";
      }
      const std::string resolved = FileUtils::resolvePath(path, callerCwdOf(ipc)).string();
      if (const auto started = service.beginImageFileAnnotation(*renderContext, resolved, options); !started) {
        return "error: " + started.error() + " (" + resolved + ")\n";
      }
      return "ok\n";
    });

    ipc.bind(noctalia::cli::msg::colorPick, [&service](const std::string& args) -> std::string {
      if (!noctalia::ipc::splitWords(args).empty()) {
        return "error: color-pick takes no arguments\n";
      }
      if (!service.available()) {
        return "error: screen capture is not available on this compositor\n";
      }
      if (service.overlayBusy()) {
        return "error: a screenshot overlay is already active\n";
      }
      auto* renderContext = PanelManager::instance().renderContext();
      if (renderContext == nullptr) {
        return "error: render context unavailable\n";
      }
      service.beginColorPick(*renderContext);
      return "ok\n";
    });
  }

} // namespace screenshot_ipc
