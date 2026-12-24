#pragma once

#include <memory>

namespace umbriel {
  class DesktopState;
}
class ConfigService;
class DesktopWidgetsController;
class GammaService;
class MprisService;
class PanelManager;
class PluginIdleWatches;
class PluginLayerHost;
class SoundPlayer;
class Wallpaper;

namespace pollen::desktop::theme {
  class ThemeService;
}

namespace scripting {
  class ScriptApiContext;
  class UmbrielSubscriptions;
} // namespace scripting

// Connects the plugin script API to the services behind it. The connect functions install the hooks that run plugin
// requests, so every service passed by reference must outlive the main loop. The publish functions copy shell state
// into the API for the script workers to read.
namespace script_api_wiring {

  struct ShellServices {
    scripting::UmbrielSubscriptions& subscriptions;
    Wallpaper& wallpaper;
    DesktopWidgetsController& desktopWidgets;
    PanelManager& panels;
    PluginIdleWatches& idleWatches;
    PluginLayerHost& layers;
  };

  void connectShell(scripting::ScriptApiContext& api, const ShellServices& shell);
  // Also publishes the current night light state and every later change.
  void connectNightLight(scripting::ScriptApiContext& api, GammaService& gamma);
  void connectMedia(scripting::ScriptApiContext& api, MprisService& mpris);
  // The player is null when audio is unavailable.
  void connectSounds(scripting::ScriptApiContext& api, const std::shared_ptr<SoundPlayer>& player);

  // The connected outputs (platform.wayland().outputs()), their wallpapers and the focused output. Publish on every
  // output change.
  void
  publishOutputs(scripting::ScriptApiContext& api, const umbriel::DesktopState& platform, const ConfigService& config);
  void publishFocusedOutput(scripting::ScriptApiContext& api, const umbriel::DesktopState& platform);
  void publishWallpaperDirectory(
      scripting::ScriptApiContext& api, const ConfigService& config, const pollen::desktop::theme::ThemeService& theme
  );
  void publishTimeFormats(scripting::ScriptApiContext& api, const ConfigService& config);

} // namespace script_api_wiring
