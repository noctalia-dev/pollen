#include "app/script_api_wiring.h"

#include "config/config_service.h"
#include "core/log.h"
#include "dbus/mpris/mpris_service.h"
#include "idle/plugin_idle_watches.h"
#include "pipewire/sound_player.h"
#include "scripting/script_api_context.h"
#include "shell/desktop/desktop_widgets_controller.h"
#include "shell/panel/panel_manager.h"
#include "shell/plugin_layer/plugin_layer_host.h"
#include "shell/wallpaper/wallpaper.h"
#include "shell/wallpaper/wallpaper_paths.h"
#include "system/gamma_service.h"
#include "theme/theme_service.h"
#include "umbriel/compositor_event_subscriptions.h"
#include "umbriel/compositor_platform.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace script_api_wiring {

  namespace {
    constexpr Logger kLog("app");
  } // namespace

  void connectShell(scripting::ScriptApiContext& api, const ShellServices& shell) {
    // Let a plugin (e.g. mpvpaper) take over an output's wallpaper surface.
    api.setWallpaperEnabledHook([&wallpaper = shell.wallpaper](const std::string& connector, bool enabled) {
      wallpaper.setOutputExternallyManaged(connector, !enabled);
    });

    // Let a plugin apply a wallpaper image (e.g. wallhaven)
    api.setWallpaperHook([&wallpaper = shell.wallpaper](const std::string& connector, const std::string& path) {
      const std::optional<std::string> target =
          connector.empty() ? std::nullopt : std::optional<std::string>{connector};
      if (!wallpaper.applyWallpaperImage(target, path)) {
        kLog.warn("plugin setWallpaper failed for \"{}\"", path);
      }
    });

    api.setWallpaperMaskHook([&desktopWidgets = shell.desktopWidgets](
                                 std::uint64_t ownerId, const std::string& outputName, const std::string& path,
                                 const std::string& wallpaperPath
                             ) {
      if (path.empty()) {
        desktopWidgets.setWallpaperMask(ownerId, outputName, std::nullopt);
        return;
      }
      desktopWidgets.setWallpaperMask(
          ownerId, outputName, OutputWallpaperMask{.ownerId = ownerId, .path = path, .wallpaperPath = wallpaperPath}
      );
    });
    api.setClearWallpaperMasksHook([&desktopWidgets = shell.desktopWidgets](std::uint64_t ownerId) {
      desktopWidgets.clearWallpaperMasks(ownerId);
    });

    // Let a plugin toggle one of its own panels.
    api.setTogglePanelHook([&panels = shell.panels](const std::string& panelId) { panels.togglePanel(panelId); });

    api.setIdleWatchHook([&idleWatches = shell.idleWatches](
                             std::uint64_t hostId, int watchId, std::uint32_t timeoutMs, bool ignoreInhibitors,
                             scripting::ScriptApiContext::IdleWatchDelivery delivery
                         ) { idleWatches.watch(hostId, watchId, timeoutMs, ignoreInhibitors, std::move(delivery)); });
    api.setIdleUnwatchHook([&idleWatches = shell.idleWatches](std::uint64_t hostId, int watchId) {
      idleWatches.unwatch(hostId, watchId);
    });
    api.setReleaseIdleWatchesHook([&idleWatches = shell.idleWatches](std::uint64_t hostId) {
      idleWatches.release(hostId);
    });
    api.setCompositorSubscribeHook([&platform = shell.platform](
                                       std::uint64_t hostId, int subscriptionId, std::vector<std::string> events,
                                       scripting::ScriptApiContext::CompositorEventDelivery delivery
                                   ) {
      platform.eventSubscriptions().subscribe(hostId, subscriptionId, std::move(events), std::move(delivery));
    });
    api.setCompositorUnsubscribeHook([&platform = shell.platform](std::uint64_t hostId, int subscriptionId) {
      platform.eventSubscriptions().unsubscribe(hostId, subscriptionId);
    });
    api.setReleaseCompositorSubscriptionsHook([&platform = shell.platform](std::uint64_t hostId) {
      platform.eventSubscriptions().release(hostId);
    });
    api.setLayerCommandHook([&layers = shell.layers](
                                scripting::PluginLayerCommand command, const std::string& entryId,
                                const scripting::PluginLayerConfigPatch& patch
                            ) { layers.command(command, entryId, patch); });

    api.setOpenPluginSettingsHook([&panels = shell.panels](const std::string&) {
      panels.openSettingsWindow("plugins");
    });
  }

  void connectNightLight(scripting::ScriptApiContext& api, GammaService& gamma) {
    const auto publish = [&api, &gamma] {
      api.setNightLightState({
          .enabled = gamma.enabled(),
          .force = gamma.forceEnabled(),
          .active = gamma.active(),
          .transitioning = gamma.transitioning(),
          .phase = gamma.nightPhase() ? "night" : "day",
          .currentTemperature = gamma.currentKelvin(),
          .targetTemperature = gamma.targetKelvin(),
          .dayTemperature = gamma.dayTemperature(),
          .nightTemperature = gamma.nightTemperature(),
          .temperatureOverride = gamma.temperatureOverride().value_or(-1),
      });
    };
    gamma.setStateSnapshotCallback(publish);
    publish();
    api.setNightLightCommandHook([&gamma](scripting::ScriptNightLightCommand command, bool value) {
      switch (command) {
      case scripting::ScriptNightLightCommand::SetEnabled:
        gamma.setEnabled(value);
        break;
      case scripting::ScriptNightLightCommand::Toggle:
        gamma.toggleEnabled();
        break;
      case scripting::ScriptNightLightCommand::SetForce:
        gamma.setForceEnabled(value);
        break;
      case scripting::ScriptNightLightCommand::ToggleForce:
        gamma.toggleForceEnabled();
        break;
      }
    });
    api.setNightLightTemperatureHook([&gamma](std::uint64_t hostId, std::optional<int> kelvin) {
      gamma.setTemperatureOverride(kelvin, hostId);
    });
    api.setReleaseNightLightTemperatureHook([&gamma](std::uint64_t hostId) {
      gamma.releaseTemperatureOverride(hostId);
    });
  }

  void connectMedia(scripting::ScriptApiContext& api, MprisService& mpris) {
    api.setMediaCommandHook([&mpris](scripting::ScriptMediaCommand command, double milliseconds) {
      const auto us = static_cast<std::int64_t>(milliseconds * 1000.0);
      switch (command) {
      case scripting::ScriptMediaCommand::PlayPause:
        mpris.playPauseActive();
        break;
      case scripting::ScriptMediaCommand::Play:
        mpris.playActive();
        break;
      case scripting::ScriptMediaCommand::Pause:
        mpris.pauseActive();
        break;
      case scripting::ScriptMediaCommand::Stop:
        mpris.stopActive();
        break;
      case scripting::ScriptMediaCommand::Next:
        mpris.nextActive();
        break;
      case scripting::ScriptMediaCommand::Previous:
        mpris.previousActive();
        break;
      case scripting::ScriptMediaCommand::Seek:
        if (const auto player = mpris.activePlayer()) {
          mpris.seek(player->busName, us);
        }
        break;
      case scripting::ScriptMediaCommand::SetPosition:
        mpris.setPositionActive(us);
        break;
      }
    });
  }

  void connectSounds(scripting::ScriptApiContext& api, const std::shared_ptr<SoundPlayer>& player) {
    const std::weak_ptr<SoundPlayer> weakPlayer = player;
    api.setLoadSoundHook(
        [weakPlayer](
            std::uint64_t ownerId, const std::string& name, const std::string& path
        ) -> std::optional<std::string> {
          const auto sounds = weakPlayer.lock();
          if (sounds == nullptr) {
            return "sound playback is unavailable";
          }
          return sounds->loadPluginSound(ownerId, name, std::filesystem::path(path));
        }
    );
    api.setPlaySoundHook([weakPlayer](std::uint64_t ownerId, const std::string& name) {
      if (const auto sounds = weakPlayer.lock()) {
        sounds->playPluginSound(ownerId, name);
      }
    });
    api.setUnloadPluginSoundsHook([weakPlayer](std::uint64_t ownerId) {
      if (const auto sounds = weakPlayer.lock()) {
        sounds->unloadPluginSounds(ownerId);
      }
    });
  }

  void
  publishOutputs(scripting::ScriptApiContext& api, const CompositorPlatform& platform, const ConfigService& config) {
    std::vector<scripting::ScriptOutputInfo> infos;
    std::unordered_map<std::string, std::string> wallpaperPaths;
    wl_output* const focused = platform.preferredInteractiveOutput();
    for (const auto& out : platform.wayland().outputs()) {
      if (!out.done || out.connectorName.empty()) {
        continue;
      }
      infos.push_back({
          .name = out.connectorName,
          .description = out.description,
          .width = out.effectiveLogicalWidth(),
          .height = out.effectiveLogicalHeight(),
          .x = out.logicalX,
          .y = out.logicalY,
          .scale = out.scale,
          .pixelWidth = out.effectivePixelWidth(),
          .pixelHeight = out.effectivePixelHeight(),
          .scaleFactor = out.configuredScale(),
          .focused = out.output == focused,
      });
      wallpaperPaths.insert_or_assign(out.connectorName, config.wallpaper().pathFor(out.connectorName));
    }
    publishFocusedOutput(api, platform);
    api.setOutputs(std::move(infos));
    api.setWallpaperPaths(std::move(wallpaperPaths));
  }

  void publishFocusedOutput(scripting::ScriptApiContext& api, const CompositorPlatform& platform) {
    const auto* focused = platform.findOutputByWl(platform.preferredInteractiveOutput());
    api.setFocusedOutputName(focused != nullptr ? focused->connectorName : std::string{});
  }

  void publishWallpaperDirectory(
      scripting::ScriptApiContext& api, const ConfigService& config, const pollen::desktop::theme::ThemeService& theme
  ) {
    // Wallpapers are a shell surface, so they follow Pollen Desktop's own mode.
    const ThemeMode mode = theme.isLightMode() ? ThemeMode::Light : ThemeMode::Dark;
    api.setWallpaperDirectory(wallpaper::resolveGlobalWallpaperDirectory(config.config().wallpaper, mode));
  }

  void publishTimeFormats(scripting::ScriptApiContext& api, const ConfigService& config) {
    api.setTimeFormat(config.config().shell.timeFormat);
    api.setDateFormat(config.config().shell.dateFormat);
  }

} // namespace script_api_wiring
