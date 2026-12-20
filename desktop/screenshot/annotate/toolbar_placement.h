#pragma once

#include "screenshot/annotate/document.h"

#include <string>
#include <unordered_map>

class WaylandConnection;
struct wl_output;

namespace screenshot::annotate {

  class OutputSurface;

  // Where each output's toolbar sits and the drag that moves it. Runtime spots are keyed by
  // wl_output so unnamed outputs stay independent while the editor is open; spots on named outputs
  // are mirrored into `saved` (the persisted tool state, keyed by connector).
  class ToolbarPlacement {
  public:
    using SavedPositions = std::unordered_map<std::string, AnnotationPoint>;

    // Default placement is centered under the top edge. Each output keeps its own dragged spot,
    // clamped so it stays reachable when that output resizes.
    void place(OutputSurface& surface, const WaylandConnection* wayland, SavedPositions& saved);
    void syncSaved(const WaylandConnection* wayland, SavedPositions& saved) const;
    void forgetAll() noexcept { m_positions.clear(); }
    void forgetMissingOutputs(const WaylandConnection& wayland);

    // Surface-local pointer position: the drag needs an absolute anchor rather than the
    // handle-relative deltas a relayout invalidates.
    void trackPointer(double surfaceX, double surfaceY) noexcept;
    void beginDrag(OutputSurface& surface);
    // Ends the drag if it runs on `surface`, or any drag without one.
    void endDrag(const OutputSurface* surface = nullptr) noexcept;
    [[nodiscard]] bool dragging() const noexcept { return m_dragSurface != nullptr; }
    void dragTo(double surfaceX, double surfaceY, const WaylandConnection* wayland, SavedPositions& saved);

  private:
    std::unordered_map<wl_output*, AnnotationPoint> m_positions;
    OutputSurface* m_dragSurface = nullptr;
    float m_grabX = 0.0F;
    float m_grabY = 0.0F;
    double m_pointerX = 0.0;
    double m_pointerY = 0.0;
  };

} // namespace screenshot::annotate
