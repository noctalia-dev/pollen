#include "screenshot/annotate/toolbar_placement.h"

#include "screenshot/annotate/output_surface.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/controls/flex.h"
#include "wayland/wayland_connection.h"

#include <optional>

namespace screenshot::annotate {

  void ToolbarPlacement::place(OutputSurface& surface, const WaylandConnection* wayland, SavedPositions& saved) {
    if (surface.toolbar.root() == nullptr) {
      return;
    }
    const WaylandOutput* output = wayland != nullptr ? wayland->outputs().find(surface.output()) : nullptr;
    auto positionIt = m_positions.find(surface.output());
    if (positionIt == m_positions.end() && output != nullptr && !output->connectorName.empty()) {
      const auto savedIt = saved.find(output->connectorName);
      if (savedIt != saved.end()) {
        positionIt = m_positions.emplace(surface.output(), savedIt->second).first;
      }
    }
    const bool remembered = positionIt != m_positions.end();
    const auto placed = surface.placeToolbar(remembered ? std::optional(positionIt->second) : std::nullopt);
    if (!placed.has_value() || !remembered) {
      return;
    }
    positionIt->second = *placed;
    if (output != nullptr && !output->connectorName.empty()) {
      saved.insert_or_assign(output->connectorName, positionIt->second);
    }
  }

  void ToolbarPlacement::syncSaved(const WaylandConnection* wayland, SavedPositions& saved) const {
    if (wayland == nullptr) {
      return;
    }
    for (const auto& [outputHandle, position] : m_positions) {
      const WaylandOutput* output = wayland->outputs().find(outputHandle);
      if (output != nullptr && !output->connectorName.empty()) {
        saved.insert_or_assign(output->connectorName, position);
      }
    }
  }

  void ToolbarPlacement::forgetMissingOutputs(const WaylandConnection& wayland) {
    std::erase_if(m_positions, [&wayland](const auto& entry) {
      return wayland.outputs().find(entry.first) == nullptr;
    });
  }

  void ToolbarPlacement::trackPointer(double surfaceX, double surfaceY) noexcept {
    m_pointerX = surfaceX;
    m_pointerY = surfaceY;
  }

  // The grab is anchored in surface coordinates rather than as a delta inside the handle,
  // because a toolbar relayout moves the handle out from under the pointer mid-drag.
  void ToolbarPlacement::beginDrag(OutputSurface& surface) {
    const Flex* toolbar = surface.toolbar.root();
    if (toolbar == nullptr) {
      return;
    }
    m_dragSurface = &surface;
    TooltipManager::instance().forceDestroy();
    m_grabX = static_cast<float>(m_pointerX) - toolbar->x();
    m_grabY = static_cast<float>(m_pointerY) - toolbar->y();
  }

  void ToolbarPlacement::endDrag(const OutputSurface* surface) noexcept {
    if (surface == nullptr || m_dragSurface == surface) {
      m_dragSurface = nullptr;
    }
  }

  void
  ToolbarPlacement::dragTo(double surfaceX, double surfaceY, const WaylandConnection* wayland, SavedPositions& saved) {
    if (m_dragSurface == nullptr) {
      return;
    }
    OutputSurface& surface = *m_dragSurface;
    m_positions.insert_or_assign(
        surface.output(),
        AnnotationPoint{
            .x = surfaceX - static_cast<double>(m_grabX),
            .y = surfaceY - static_cast<double>(m_grabY),
        }
    );
    place(surface, wayland, saved);
    surface.layer().requestRedraw();
  }

} // namespace screenshot::annotate
