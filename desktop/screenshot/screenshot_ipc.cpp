#include "screenshot/screenshot_ipc.h"

#include "cli/parse.h"
#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "config/schema/ranges.h"
#include "ipc/ipc_service.h"
#include "shell/panel/panel_manager.h"
#include "util/file_utils.h"

#include <array>
#include <charconv>
#include <format>
#include <utility>

namespace {

  std::optional<std::int32_t> parseScreenshotQuality(std::string_view text) {
    std::int32_t value = 0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    const auto& range = pollen::desktop::config::schema::kScreenshotQualityRange;
    if (result.ec != std::errc{} || result.ptr != end || value < *range.min || value > *range.max) {
      return std::nullopt;
    }
    return value;
  }

  std::expected<RenderContext*, std::string>
  overlayContext(const ScreenshotService& service, bool needsCapture = true) {
    if (needsCapture && !service.available()) {
      return std::unexpected("screen capture requires the umbriel-screen-capture-v1 protocol");
    }
    if (service.overlayBusy()) {
      return std::unexpected("a screenshot overlay is already active");
    }
    auto* context = PanelManager::instance().renderContext();
    if (context == nullptr) {
      return std::unexpected("render context unavailable");
    }
    return context;
  }

  struct ScreenshotBoolFlag {
    std::string_view on;
    std::string_view off;
    bool ShellConfig::ScreenshotConfig::* field;
  };

  constexpr std::array kScreenshotBoolFlags{
      ScreenshotBoolFlag{"--save-to-file", "--no-save-to-file", &ShellConfig::ScreenshotConfig::saveToFile},
      ScreenshotBoolFlag{
          "--copy-to-clipboard", "--no-copy-to-clipboard", &ShellConfig::ScreenshotConfig::copyToClipboard
      },
      ScreenshotBoolFlag{"--pipe-to-command", "--no-pipe-to-command", &ShellConfig::ScreenshotConfig::pipeToCommand},
      ScreenshotBoolFlag{"--freeze-screen", "--no-freeze-screen", &ShellConfig::ScreenshotConfig::freezeScreen},
      ScreenshotBoolFlag{"--confirm-region", "--no-confirm-region", &ShellConfig::ScreenshotConfig::confirmRegion},
      ScreenshotBoolFlag{
          "--remember-last-region", "--no-remember-last-region", &ShellConfig::ScreenshotConfig::rememberLastRegion
      },
      ScreenshotBoolFlag{"--show-cursor", "--no-show-cursor", &ShellConfig::ScreenshotConfig::showCursor},
      ScreenshotBoolFlag{"--annotate", "--no-annotate", &ShellConfig::ScreenshotConfig::annotate},
      ScreenshotBoolFlag{
          "--skip-annotate-on-copy-save", "--no-skip-annotate-on-copy-save",
          &ShellConfig::ScreenshotConfig::skipAnnotateOnCopySave
      },
      ScreenshotBoolFlag{
          "--append-mode-suffix", "--no-append-mode-suffix", &ShellConfig::ScreenshotConfig::appendModeSuffix
      },
  };

} // namespace

namespace screenshot::ipc {

  std::expected<screenshot::ScreenshotRequest, std::string> parseOptions(
      const pollen::desktop::cli::ParsedArgs& args, ShellConfig::ScreenshotConfig base,
      std::optional<std::string_view> callerCwd
  ) {
    for (const ScreenshotBoolFlag& flag : kScreenshotBoolFlags) {
      const bool on = args.has(flag.on);
      const bool off = args.has(flag.off);
      if (on && off) {
        return std::unexpected(std::format("{} and {} cannot be combined", flag.on, flag.off));
      }
      if (on || off) {
        base.*flag.field = on;
      }
    }
    if (args.has("--pipe-command")) {
      base.pipeCommand = args.value("--pipe-command");
    }
    if (args.has("--filename-pattern")) {
      base.filenamePattern = args.value("--filename-pattern");
    }
    if (args.has("--directory")) {
      const std::string_view directory = args.value("--directory");
      base.directory = directory.empty() ? std::string() : FileUtils::resolvePath(directory, callerCwd).string();
    }
    if (args.has("--format")) {
      base.format = *enumFromKey(kScreenshotFormats, args.value("--format"));
    }
    if (args.has("--quality")) {
      const std::string_view quality = args.value("--quality");
      const auto value = parseScreenshotQuality(quality);
      if (!value) {
        return std::unexpected(std::format("invalid value '{}' for --quality (expected 1 to 100)", quality));
      }
      base.quality = *value;
    }
    return screenshot::screenshotRequest(base);
  }

  void registerIpc(IpcService& ipc, const ConfigService& configService, ScreenshotService& service) {
    const auto optionsFor = [&configService, &ipc](const IpcService::Args& args) {
      return parseOptions(args, configService.config().shell.screenshot, ipc.callerCwd());
    };

    ipc.bind(
        pollen::desktop::cli::msg::screenshotRegion,
        [&service, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          if (auto started = service.captureRegion(*options); !started) {
            return std::unexpected(std::move(started).error());
          }
          return {};
        }
    );

    ipc.bind(
        pollen::desktop::cli::msg::screenshotAll,
        [&service, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          if (auto started = service.captureAll(*options); !started) {
            return std::unexpected(std::move(started).error());
          }
          return {};
        }
    );

    ipc.bind(
        pollen::desktop::cli::msg::screenshotOutput,
        [&service, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          const bool pick = args.has(pollen::desktop::cli::kMsgScreenshotPickFlag);
          if (pick && !args.joinedRemaining.empty()) {
            return std::unexpected("--pick cannot be combined with a monitor");
          }
          if (auto result = pick ? service.pickOutput(*options) : service.captureOutput(args.joinedRemaining, *options);
              !result) {
            return std::unexpected(std::move(result).error());
          }
          return {};
        }
    );

    ipc.bind(
        pollen::desktop::cli::msg::screenshotAnnotate,
        [&service, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          auto context = overlayContext(service);
          if (!context) {
            return std::unexpected(std::move(context).error());
          }
          service.beginAnnotation(**context, *options, true);
          return {};
        }
    );

    ipc.bind(
        pollen::desktop::cli::msg::screenshotWindow,
        [&service, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          if (auto result = service.captureFocusedWindow(*options); !result) {
            return std::unexpected(std::move(result).error());
          }
          return {};
        }
    );

    // The live annotator only needs capture support when the user freezes the screen.
    ipc.bind(
        pollen::desktop::cli::msg::annotate,
        [&service, &ipc, optionsFor](const IpcService::Args& args) -> IpcService::Result {
          auto options = optionsFor(args);
          if (!options) {
            return std::unexpected(std::move(options).error());
          }
          auto context = overlayContext(service, /*needsCapture=*/false);
          if (!context) {
            return std::unexpected(std::move(context).error());
          }
          if (args.joinedRemaining.empty()) {
            service.beginAnnotation(**context, *options, false);
            return {};
          }
          const auto resolved = FileUtils::resolvePath(args.joinedRemaining, ipc.callerCwd()).string();
          if (const auto started = service.beginImageFileAnnotation(**context, resolved, *options); !started) {
            return std::unexpected(started.error() + " (" + resolved + ")");
          }
          return {};
        }
    );

    ipc.bind(pollen::desktop::cli::msg::colorPick, [&service](const IpcService::Args&) -> IpcService::Result {
      if (auto started = service.beginColorPick(); !started) {
        return std::unexpected(std::move(started).error());
      }
      return {};
    });
  }

} // namespace screenshot::ipc
