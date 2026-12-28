#include "shell/wallpaper/wallpaper_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/lock_appearance.h"
#include "shell/wallpaper/wallpaper.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  std::optional<std::string> unknownOutputError(const WaylandConnection& wayland, std::string_view connector) {
    std::vector<std::string> known;
    for (const auto& output : wayland.outputs()) {
      if (!output.connectorName.empty()) {
        known.push_back(output.connectorName);
      }
    }
    if (std::ranges::contains(known, connector)) {
      return std::nullopt;
    }
    const std::string suffix =
        known.empty() ? std::string() : std::string("; known: ") + StringUtils::join(known, ", ");
    return "unknown output \"" + std::string(connector) + "\"" + suffix;
  }

} // namespace

std::map<std::string, std::string>
wallpaper::backgrounds(const ConfigService& config, std::span<const WaylandOutput> outputs) {
  const auto& settings = config.config().wallpaper;
  const auto& paths = config.wallpaper();
  std::map<std::string, std::string> wallpapers{{"", settings.enabled ? paths.defaultPath() : std::string{}}};
  if (settings.enabled) {
    for (const auto& output : outputs) {
      const auto& name = output.connectorName;
      if (!name.empty()) {
        wallpapers[name] = outputEnabled(settings, output) ? paths.pathFor(name) : std::string{};
      }
    }
  }
  return wallpapers;
}

pollen::desktop::ipc::appearance::Panel wallpaper::lockPanel(const ConfigService& config) {
  const auto& shell = config.config().shell;
  return {
      detachedPanelBackgroundOpacityForTransparencyMode(shell.panel.transparencyMode), shell.material.compositorBlur
  };
}

nlohmann::json wallpaper::lockAppearance(const ConfigService& config, std::span<const WaylandOutput> outputs) {
  namespace wire = pollen::desktop::ipc::appearance;
  const auto& shell = config.config().shell;
  const auto panel = lockPanel(config);
  auto paths = backgrounds(config, outputs);
  auto fallback = paths.extract("");
  return {
      {wire::panelOpacity, panel.opacity},
      {wire::panelBlur, panel.blur},
      {wire::timeFormat, shell.timeFormat},
      {wire::cornerRadiusScale, shell.cornerRadiusScale},
      {wire::dateFormat, shell.dateFormat},
      {wire::passwordStyle, enumToKey(kPasswordMaskStyles, shell.passwordMaskStyle)},
      {wire::defaultPath, std::move(fallback.mapped())},
      {wire::wallpapers, std::move(paths)}
  };
}

void wallpaper::registerIpc(
    IpcService& ipc, const ConfigService& config, const WaylandConnection& wayland, Wallpaper& wallpaper
) {
  ipc.bindRequest(
      pollen::desktop::ipc::cmd::lockAppearance, [&config, &wayland](const nlohmann::json&) -> IpcService::Result {
        return lockAppearance(config, wayland.outputs());
      }
  );

  const auto switchHandler = [&wayland, &wallpaper](WallpaperRotation::Pick pick) {
    return [&wayland, &wallpaper, pick](const IpcService::Args& args) -> IpcService::Result {
      std::optional<std::string_view> connector;
      if (!args.positionals.empty()) {
        connector = args.positionals.front();
        if (auto error = unknownOutputError(wayland, *connector)) {
          return std::unexpected(std::move(*error));
        }
      }
      switch (wallpaper.rotation().switchTo(pick, connector)) {
      case WallpaperRotation::Outcome::Changed:
        return {};
      case WallpaperRotation::Outcome::NoChange:
        return "no other wallpaper available to switch to";
      case WallpaperRotation::Outcome::Unavailable:
        return std::unexpected("no wallpapers available or wallpaper disabled");
      }
      return std::unexpected("failed to switch wallpaper");
    };
  };

  ipc.bind(pollen::desktop::cli::msg::wallpaperRandom, switchHandler(WallpaperRotation::Pick::Random));
  ipc.bind(pollen::desktop::cli::msg::wallpaperNext, switchHandler(WallpaperRotation::Pick::Next));
  ipc.bind(pollen::desktop::cli::msg::wallpaperPrevious, switchHandler(WallpaperRotation::Pick::Previous));

  ipc.bind(
      pollen::desktop::cli::msg::wallpaperGet, [&config, &wayland](const IpcService::Args& args) -> IpcService::Result {
        if (args.positionals.empty()) {
          return config.wallpaper().defaultPath();
        }
        const auto connector = args.positionals.front();
        if (auto error = unknownOutputError(wayland, connector)) {
          return std::unexpected(std::move(*error));
        }
        return config.wallpaper().pathFor(std::string(connector));
      }
  );

  ipc.bind(
      pollen::desktop::cli::msg::wallpaperSet,
      [&ipc, &wayland, &wallpaper](const IpcService::Args& args) -> IpcService::Result {
        std::optional<std::string> connector;
        if (args.positionals.size() == 2) {
          connector = args.positionals.front();
          if (auto error = unknownOutputError(wayland, *connector)) {
            return std::unexpected(std::move(*error));
          }
        }
        if (!wallpaper.applyWallpaperImage(connector, args.positionals.back(), ipc.callerCwd())) {
          return std::unexpected("path does not exist or is not a regular file");
        }
        return {};
      }
  );
}
