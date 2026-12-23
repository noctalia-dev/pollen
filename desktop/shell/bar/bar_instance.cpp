#include "shell/bar/bar_instance.h"

#include "shell/bar/bar_context.h"
#include "shell/panel/panel_manager.h"
#include "shell/tooltip/tooltip_manager.h"
#include "umbriel/compositor_platform.h"

#include <algorithm>

BarInstance::BarInstance(
    const BarContext& context, const WaylandOutput& onOutput, std::size_t index, const BarConfig& config
)
    : outputName(onOutput.name), output(onOutput.output), outputLogicalX(onOutput.logicalX),
      outputLogicalY(onOutput.logicalY), outputLogicalWidth(onOutput.effectiveLogicalWidth()),
      outputLogicalHeight(onOutput.effectiveLogicalHeight()), barIndex(index), barConfig(config), m_context(context) {}

BarInstance::~BarInstance() {
  // The dispatcher dies before the scene, so it cannot report the hovered area's destruction.
  if (surface) {
    TooltipManager::instance().forceDestroyForParent(surface->layerSurface());
  }
}

std::pair<float, float> BarInstance::originOnOutput(const WaylandOutput& outputInfo) const {
  const std::uint32_t anchor = surface->anchor();
  const bool aTop = (anchor & LayerShellAnchor::Top) != 0;
  const bool aBottom = (anchor & LayerShellAnchor::Bottom) != 0;
  const bool aLeft = (anchor & LayerShellAnchor::Left) != 0;
  const bool aRight = (anchor & LayerShellAnchor::Right) != 0;
  const auto mTop = static_cast<float>(surface->marginTop());
  const auto mRight = static_cast<float>(surface->marginRight());
  const auto mBottom = static_cast<float>(surface->marginBottom());
  const auto mLeft = static_cast<float>(surface->marginLeft());
  const auto surfW = static_cast<float>(surface->width());
  const auto surfH = static_cast<float>(surface->height());
  const auto outputW = static_cast<float>(outputInfo.effectiveLogicalWidth());
  const auto outputH = static_cast<float>(outputInfo.effectiveLogicalHeight());

  float x = mLeft;
  float y = mTop;
  if (aRight && !aLeft) {
    x = std::max(0.0F, outputW - mRight - surfW);
  }

  if (aBottom && !aTop) {
    y = std::max(0.0F, outputH - mBottom - surfH);
  }
  return {x, y};
}

std::pair<float, float> BarInstance::toOutputLocal(float surfaceX, float surfaceY) const {
  if (const auto* info = m_context.platform.findOutputByWl(output); info != nullptr && info->hasUsableGeometry()) {
    const auto [x, y] = originOnOutput(*info);
    return {surfaceX + x, surfaceY + y};
  }
  return {surfaceX, surfaceY};
}

void BarInstance::openPanelAt(
    float surfaceX, float surfaceY, std::string_view panelId, std::string_view context, bool toggle
) {
  auto& panelManager = PanelManager::instance();
  const auto [anchorX, anchorY] = toOutputLocal(surfaceX, surfaceY);
  const PanelOpenRequest request{
      .output = output,
      .anchorX = anchorX,
      .anchorY = anchorY,
      .hasAnchorPosition = true,
      .context = context,
      .sourceBarName = barConfig.name,
  };
  if (toggle) {
    panelManager.togglePanel(std::string(panelId), request);
  } else if (panelId == "control-center") {
    panelManager.showPanel("control-center", request);
  } else {
    panelManager.openPanel(std::string(panelId), request);
  }
}
