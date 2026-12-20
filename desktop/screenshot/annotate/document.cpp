#include "screenshot/annotate/document.h"

#include "screenshot/annotate/geometry.h"

#include <string>
#include <utility>

namespace screenshot::annotate {

  void Document::setCrop(std::optional<AnnotationRect> crop) {
    m_crop = crop;
    ++m_generation;
  }

  void Document::beginInteraction() {
    m_undo.push_back(m_annotations);
    while (m_undo.size() > kHistoryLimit) {
      m_undo.pop_front();
    }
    m_redo.clear();
    m_interactionOpen = true;
  }

  void Document::discardInteraction() {
    m_interactionOpen = false;
    if (m_undo.empty()) {
      return;
    }
    m_annotations = std::move(m_undo.back());
    m_undo.pop_back();
    ++m_generation;
  }

  Annotation& Document::push(Annotation annotation) {
    m_annotations.push_back(std::move(annotation));
    ++m_generation;
    return m_annotations.back();
  }

  Annotation* Document::active() {
    if (!m_interactionOpen || m_annotations.empty()) {
      return nullptr;
    }
    return &m_annotations.back();
  }

  void Document::erase(std::size_t index) {
    if (index >= m_annotations.size()) {
      return;
    }
    m_annotations.erase(m_annotations.begin() + static_cast<std::ptrdiff_t>(index));
    ++m_generation;
  }

  std::size_t Document::eraseAlong(AnnotationPoint from, AnnotationPoint to, double radius) {
    std::size_t removed = 0;
    for (std::size_t i = m_annotations.size(); i > 0; --i) {
      if (annotationIntersectsSegment(m_annotations[i - 1], from, to, radius)) {
        m_annotations.erase(m_annotations.begin() + static_cast<std::ptrdiff_t>(i - 1));
        ++removed;
      }
    }
    if (removed > 0) {
      renumber();
      ++m_generation;
    }
    return removed;
  }

  std::optional<std::size_t> Document::hitTest(AnnotationPoint point, double tolerance) const {
    for (std::size_t i = m_annotations.size(); i > 0; --i) {
      if (annotationIntersectsSegment(m_annotations[i - 1], point, point, tolerance)) {
        return i - 1;
      }
    }
    return std::nullopt;
  }

  void Document::offset(std::size_t index, double dx, double dy) {
    if (index >= m_annotations.size()) {
      return;
    }
    for (auto& point : m_annotations[index].points) {
      point.x += dx;
      point.y += dy;
    }
    ++m_generation;
  }

  bool Document::undo() {
    if (m_undo.empty()) {
      return false;
    }
    m_redo.push_back(m_annotations);
    while (m_redo.size() > kHistoryLimit) {
      m_redo.pop_front();
    }
    m_annotations = std::move(m_undo.back());
    m_undo.pop_back();
    renumber();
    ++m_generation;
    return true;
  }

  bool Document::redo() {
    if (m_redo.empty()) {
      return false;
    }
    m_undo.push_back(m_annotations);
    while (m_undo.size() > kHistoryLimit) {
      m_undo.pop_front();
    }
    m_annotations = std::move(m_redo.back());
    m_redo.pop_back();
    renumber();
    ++m_generation;
    return true;
  }

  void Document::renumber() {
    int count = 0;
    for (auto& annotation : m_annotations) {
      if (annotation.tool == AnnotationTool::Numbering) {
        ++count;
        annotation.text = std::to_string(count);
      }
    }
  }

  void Document::clear() {
    m_annotations.clear();
    m_undo.clear();
    m_redo.clear();
    m_crop.reset();
    m_interactionOpen = false;
    ++m_generation;
  }

} // namespace screenshot::annotate
