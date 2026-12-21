#include "screenshot/options.h"

namespace screenshot {

  ScreenshotRequest screenshotRequest(const ShellConfig::ScreenshotConfig& config) {
    return ScreenshotRequest{
        .capture =
            {
                .freezeScreen = config.freezeScreen,
                .confirmRegion = config.confirmRegion,
                .rememberLastRegion = config.rememberLastRegion,
                .regionModifier = config.regionModifier,
                .regionBorderWidth = config.regionBorderWidth,
                .regionDimOpacity = config.regionDimOpacity,
                .showRegionHint = config.showRegionHint,
                .showRegionDimensions = config.showRegionDimensions,
                .showCursor = config.showCursor,
                .annotate = config.annotate,
                .skipAnnotateOnCopySave = config.skipAnnotateOnCopySave,
            },
        .delivery = {
            .saveToFile = config.saveToFile,
            .copyToClipboard = config.copyToClipboard,
            .pipeToCommand = config.pipeToCommand,
            .pipeCommand = config.pipeCommand,
            .directory = config.directory,
            .filenamePattern = config.filenamePattern,
            .appendModeSuffix = config.appendModeSuffix,
            .format = config.format,
            .quality = config.quality,
        },
    };
  }

  ScreenshotRequest screenshotRequest(const Config& config) { return screenshotRequest(config.shell.screenshot); }

  bool hasAnyOutput(const DeliveryOptions& options) {
    return options.saveToFile || options.copyToClipboard || (options.pipeToCommand && !options.pipeCommand.empty());
  }

  bool needsScreenshotPath(const DeliveryOptions& options) {
    return options.saveToFile || (options.pipeToCommand && !options.pipeCommand.empty());
  }

} // namespace screenshot
