#include "shell/panel/panel_backdrop.h"

#include "config/config_service.h"
#include "render/render_context.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "ui/palette.h"
#include "umbriel/desktop_state.h"

#include <utility>

PanelBackdrop::PanelBackdrop() = default;
PanelBackdrop::~PanelBackdrop() = default;

void PanelBackdrop::initialize(
    umbriel::DesktopState& platform, const ConfigService& config, RenderContext& renderContext
) {
  m_platform = &platform;
  m_config = &config;
  m_renderContext = &renderContext;
}

void PanelBackdrop::onOutputChange() {
  std::erase_if(m_surfaces, [this](const auto& entry) {
    return !entry.second->isRunning() || !m_platform->wayland().outputs().find(entry.first);
  });
  // Establish stacking below bars before they map. Allocate a buffer only when shading is first used.
  for (const auto& output : m_platform->wayland().outputs()) {
    if (!output.done || !output.output || !output.hasUsableGeometry() || m_surfaces.contains(output.output)) {
      continue;
    }
    auto surface = std::make_unique<LayerSurface>(
        m_platform->wayland(),
        LayerSurfaceConfig{
            .nameSpace = "pollen-panel-backdrop",
            .anchor = LayerShellAnchor::Top | LayerShellAnchor::Left,
            .width = 1,
            .height = 1,
            .exclusiveZone = -1,
            .defaultWidth = 1,
            .defaultHeight = 1
        }
    );
    surface->setClickThrough(true);
    if (surface->initialize(output.output)) {
      m_surfaces.emplace(output.output, std::move(surface));
    }
  }
}

void PanelBackdrop::apply(wl_output* output, float progress) {
  const auto it = m_surfaces.find(output);
  if (it == m_surfaces.end()) {
    return;
  }
  auto& surface = *it->second;
  const auto& config = m_config->config().backdrop;
  const auto* info = m_platform->wayland().outputs().find(output);
  if (!config.enabled || progress <= 0 || config.tintIntensity <= 0 || !info || !info->hasUsableGeometry()) {
    surface.clearMaterial();
    return;
  }
  surface.setRenderContext(m_renderContext);
  LayerMaterial material{};
  material.width = static_cast<float>(info->effectiveLogicalWidth());
  material.height = static_cast<float>(info->effectiveLogicalHeight());
  material.tint = shell::materialColor(rgba(0, 0, 0, 1));
  material.detached = true;
  material.opacity = progress * config.tintIntensity;
  surface.setMaterial(material);
}
