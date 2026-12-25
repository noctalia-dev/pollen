#include "shell/panel/panel_policy.h"

#include "config/config_types.h"
#include "scripting/plugin_panel_shell.h"
#include "shell/panel/panel.h"

namespace panel_policy {

  namespace {

    struct BuiltinPanel {
      PanelPlacement placement;
      const std::string& position;
      bool openNearClick;
    };

    std::optional<BuiltinPanel> builtinPanel(const Config& config, std::string_view panelId) {
      const auto& pc = config.shell.panel;
      if (panelId == "control-center") {
        return BuiltinPanel{pc.controlCenterPlacement, pc.controlCenterPosition, pc.openNearClickControlCenter};
      }
      if (panelId == "launcher") {
        return BuiltinPanel{pc.launcherPlacement, pc.launcherPosition, pc.openNearClickLauncher};
      }
      if (panelId == "clipboard") {
        return BuiltinPanel{pc.clipboardPlacement, pc.clipboardPosition, pc.openNearClickClipboard};
      }
      if (panelId == "wallpaper") {
        return BuiltinPanel{pc.wallpaperPlacement, pc.wallpaperPosition, pc.openNearClickWallpaper};
      }
      if (panelId == "session") {
        return BuiltinPanel{pc.sessionPlacement, pc.sessionPosition, pc.openNearClickSession};
      }
      return std::nullopt;
    }

    bool isPluginPanel(std::string_view panelId) { return panelId.contains(':'); }

  } // namespace

  // Delay exclusive focus until the attached panel has mapped above the bar.
  KeyboardPlan keyboardPlan(LayerShellKeyboard mode, bool attached) {
    if (attached && mode != LayerShellKeyboard::None) {
      return {.initial = LayerShellKeyboard::None, .relaxed = LayerShellKeyboard::Exclusive};
    }
    return {.initial = mode};
  }

  std::string position(const Config& config, std::string_view panelId, const Panel& panel) {
    if (isPluginPanel(panelId)) {
      return std::string(panel.panelScreenPosition());
    }
    const auto builtin = builtinPanel(config, panelId);
    return builtin ? builtin->position : "auto";
  }

  bool opensNearClick(const Config& config, std::string_view panelId, const Panel& panel) {
    // A floating panel pinned to a fixed screen position ignores open-near-click.
    if (isPluginPanel(panelId)) {
      const bool pinned = panel.panelPlacement() == PanelPlacement::Floating
          && panel.panelScreenPosition() != "auto"
          && panel.panelScreenPosition() != "center";
      return !pinned && panel.panelOpenNearClick();
    }
    if (panelId == "tray-drawer") {
      return true;
    }
    const auto builtin = builtinPanel(config, panelId);
    return builtin
        && builtin->placement != PanelPlacement::Fullscreen
        && builtin->openNearClick
        && (builtin->placement != PanelPlacement::Floating || builtin->position == "auto");
  }

  LayerShellLayer floatingLayer(const Config& config, std::string_view panelId, const Panel& panel) {
    return builtinPanel(config, panelId) || scripting::panelLayerFollowsFloating(panel.panelLayerToken())
        ? LayerShellLayer::Overlay
        : panel.layer();
  }

  LayerShellLayer attachedLayer(std::string_view barLayer) {
    return barLayer == "auto" ? LayerShellLayer::Overlay : layerShellLayerFromConfig(barLayer);
  }

} // namespace panel_policy
