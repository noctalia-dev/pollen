#pragma once

#include "capture/annotation_document.h"
#include "capture/annotation_tools.h"

#include <cstddef>
#include <functional>
#include <optional>

namespace capture {

  class AnnotationSurface;

  // One press-drag-release on the canvas with the current tool: drawing a mark, moving or erasing
  // annotations, or dragging the crop. Only one gesture runs at a time, owned by the surface the
  // press landed on; points are in canvas coordinates.
  class AnnotationGesture {
  public:
    // Repaints the surface's active layer from the gesture's current target.
    using RedrawCallback = std::function<void(AnnotationSurface& surface)>;

    explicit AnnotationGesture(RedrawCallback redrawActive);

    // Returns the index of a new Text annotation that still needs its caret.
    std::optional<std::size_t> press(
        AnnotationSurface& surface, AnnotationDocument& document, const AnnotationToolState& tools,
        AnnotationPoint point
    );
    // `shiftHeld` snaps shapes to 45 degrees or a square.
    void motion(
        AnnotationSurface& surface, AnnotationDocument& document, const AnnotationToolState& tools,
        AnnotationPoint point, bool shiftHeld
    );
    void release(AnnotationDocument& document, const AnnotationToolState& tools);
    // Escape: drops the half-made change and repaints.
    void cancel(AnnotationDocument& document);
    // Forgets the gesture; the caller settles its document interaction.
    void reset() noexcept;

    [[nodiscard]] bool active() const noexcept { return m_active && m_surface != nullptr; }
    [[nodiscard]] bool activeOn(const AnnotationSurface& surface) const noexcept {
      return m_active && m_surface == &surface;
    }
    [[nodiscard]] AnnotationSurface* surface() const noexcept { return m_surface; }
    // The annotation being moved, which the committed layer leaves out while it is on the active one.
    [[nodiscard]] std::optional<std::size_t> movingIndex(const AnnotationSurface& surface) const noexcept {
      return m_surface == &surface ? m_moveIndex : std::nullopt;
    }
    // What the active layer shows: the moved annotation or the one being drawn.
    [[nodiscard]] const Annotation* target(AnnotationDocument& document) const;

  private:
    RedrawCallback m_redrawActive;
    AnnotationSurface* m_surface = nullptr;
    bool m_active = false;
    AnnotationPoint m_last{};
    std::optional<std::size_t> m_moveIndex;
    bool m_moved = false;
    bool m_cropDragging = false;
    AnnotationPoint m_cropStart{};
  };

} // namespace capture
