#pragma once

#include <memory>
#include <unordered_map>

namespace umbriel {
  class DesktopState;
}
class ConfigService;
class LayerSurface;
class RenderContext;
struct wl_output;

// The shade behind an open panel: one surface per output, mapped below the bars.
class PanelBackdrop {
public:
  PanelBackdrop();
  ~PanelBackdrop();

  void initialize(umbriel::DesktopState& platform, const ConfigService& config, RenderContext& renderContext);
  void onOutputChange();
  // Shades the output by the panel's reveal progress; 0 clears it.
  void apply(wl_output* output, float progress);

private:
  umbriel::DesktopState* m_platform = nullptr;
  const ConfigService* m_config = nullptr;
  RenderContext* m_renderContext = nullptr;
  std::unordered_map<wl_output*, std::unique_ptr<LayerSurface>> m_surfaces;
};
