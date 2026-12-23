#include "screenshot/annotate/panels/zoom_panel.h"

#include "render/core/renderer.h"
#include "screenshot/annotate/panels/panel_frame.h"
#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/controls/label.h"
#include "ui/style.h"

#include <cmath>
#include <format>
#include <utility>

namespace screenshot::annotate {
  namespace {

    constexpr float kZoomLabelWidth = 40.0F;
  } // namespace

  std::unique_ptr<Flex> ZoomPanel::build(Actions actions) {
    auto panel = popoverRow();
    addGhostButton(*panel, "zoom-out", "bar.annotate.zoom-out", std::move(actions.zoomOut));
    m_label = static_cast<Label*>(panel->addChild(
        ui::label({
            .font = {.size = Style::fontSizeCaption},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .minWidth = kZoomLabelWidth,
            .textAlign = TextAlign::Center,
        })
    ));
    addGhostButton(*panel, "zoom-in", "bar.annotate.zoom-in", std::move(actions.zoomIn));
    addGhostButton(*panel, "zoom-reset", "bar.annotate.zoom-reset", std::move(actions.reset));
    m_panel = panel.get();
    return panel;
  }

  void ZoomPanel::refresh(double zoom, bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    const bool needsLayout = showAnnotationNode(m_panel, open);
    if (m_label != nullptr) {
      // Percent of the fitted view, the size the editor opens at.
      m_label->setText(std::format("{}%", std::lround(zoom * 100.0)));
    }
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void ZoomPanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

} // namespace screenshot::annotate
