#pragma once

#include "screenshot/annotate/annotation.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace screenshot::annotate {

  // Freehand/shape editing model with one undo step per pointer gesture.
  class Document {
  public:
    static constexpr std::size_t kHistoryLimit = 50;

    const std::vector<Annotation>& annotations() const noexcept { return m_annotations; }
    std::optional<AnnotationRect> crop() const noexcept { return m_crop; }
    // Crop is an export parameter, not document content, so it stays out of undo history.
    void setCrop(std::optional<AnnotationRect> crop);

    void beginInteraction();
    void discardInteraction();
    bool interactionOpen() const noexcept { return m_interactionOpen; }
    void endInteraction() noexcept { m_interactionOpen = false; }

    Annotation& push(Annotation annotation);
    Annotation* active();
    void erase(std::size_t index);
    // Removes every annotation the segment touches, topmost first. Returns the number removed.
    std::size_t eraseAlong(AnnotationPoint from, AnnotationPoint to, double radius);
    std::optional<std::size_t> hitTest(AnnotationPoint point, double tolerance) const;
    void offset(std::size_t index, double dx, double dy);

    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();
    bool canUndo() const noexcept { return !m_undo.empty(); }
    bool canRedo() const noexcept { return !m_redo.empty(); }

    // Relabels Numbering annotations 1..n in list order.
    void renumber();
    void clear();

    // Bumps on every mutation; the overlay compares it to decide on a full re-raster.
    std::uint64_t generation() const noexcept { return m_generation; }
    void touch() noexcept { ++m_generation; }

  private:
    std::vector<Annotation> m_annotations;
    std::deque<std::vector<Annotation>> m_undo;
    std::deque<std::vector<Annotation>> m_redo;
    std::optional<AnnotationRect> m_crop;
    std::uint64_t m_generation = 0;
    bool m_interactionOpen = false;
  };

} // namespace screenshot::annotate
