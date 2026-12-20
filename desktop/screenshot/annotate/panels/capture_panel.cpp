#include "screenshot/annotate/panels/capture_panel.h"

#include "render/core/renderer.h"
#include "screenshot/annotate/panels/panel_frame.h"
#include "ui/controls/flex.h"

#include <utility>

namespace screenshot::annotate {

  std::unique_ptr<Flex> CapturePanel::build(Actions actions) {
    auto panel = popoverRow();
    addGhostButton(*panel, "screenshot", "bar.annotate.capture-new-region", std::move(actions.captureRegion));
    addGhostButton(*panel, "app-window", "bar.annotate.capture-window", std::move(actions.captureWindow));
    m_panel = panel.get();
    return panel;
  }

  void CapturePanel::refresh(bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    const bool needsLayout = showAnnotationNode(m_panel, open);
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void CapturePanel::position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight) {
    placePopover(m_panel, toolbar, anchor, surfaceWidth, surfaceHeight);
  }

} // namespace screenshot::annotate
