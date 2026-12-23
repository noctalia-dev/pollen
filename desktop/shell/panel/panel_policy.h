#pragma once

#include "shell/wayland/layer_surface.h"

#include <optional>
#include <string>
#include <string_view>

class Panel;
struct Config;

// What the config and a panel's own preferences say about where and how it opens.
namespace panel_policy {

  // Layer-shell keyboard interactivity for a panel surface: `initial` is applied at
  // map time, `relaxed` (when set) shortly after.
  struct KeyboardPlan {
    LayerShellKeyboard initial = LayerShellKeyboard::None;
    std::optional<LayerShellKeyboard> relaxed;
  };

  [[nodiscard]] KeyboardPlan keyboardPlan(LayerShellKeyboard mode, bool attached);
  // Screen position (one of kPanelPositions). "auto" follows the bar.
  [[nodiscard]] std::string position(const Config& config, std::string_view panelId, const Panel& panel);
  [[nodiscard]] bool opensNearClick(const Config& config, std::string_view panelId, const Panel& panel);
  [[nodiscard]] LayerShellLayer floatingLayer(const Config& config, std::string_view panelId, const Panel& panel);
  // Layer of a panel attached to a bar with this layer setting.
  [[nodiscard]] LayerShellLayer attachedLayer(std::string_view barLayer);

} // namespace panel_policy
