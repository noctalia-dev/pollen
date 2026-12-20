#include "screenshot/annotate/tool_settings.h"

#include <utility>

namespace screenshot::annotate {

  ToolSettings::ToolSettings(Setter set) : m_set(std::move(set)) {}

  void ToolSettings::replace(const AnnotationToolState& state) {
    m_state = state;
    for (std::size_t i = 0; i < kAnnotationToolCount; ++i) {
      m_state.width[i] = clampAnnotationToolWidth(static_cast<AnnotationTool>(i), m_state.width[i]);
    }
  }

  void ToolSettings::ensureAvailable(AnnotationMode mode) {
    if (!annotationToolAvailable(m_state.tool, mode)) {
      m_state.tool = AnnotationTool::Brush;
    }
  }

  void ToolSettings::setColor(AnnotationColor color) { m_state.color[annotationToolIndex(m_state.tool)] = color; }

  void ToolSettings::adjustWidth(double delta) {
    const std::size_t index = annotationToolIndex(m_state.tool);
    m_state.width[index] = clampAnnotationToolWidth(m_state.tool, m_state.width[index] + delta);
  }

  bool ToolSettings::applySizePreset(std::size_t index) {
    if (index >= kAnnotationSizePresets.size()) {
      return false;
    }
    const AnnotationTool tool = m_state.tool;
    m_state.width[annotationToolIndex(tool)] =
        clampAnnotationToolWidth(tool, annotationToolDefaultWidth(tool) * kAnnotationSizePresets[index]);
    return true;
  }

  void ToolSettings::cycleFill(bool forward) { m_state.fill = nextAnnotationFillMode(m_state.fill, forward); }

  void ToolSettings::persist() const {
    if (m_set) {
      writeAnnotationToolState(m_state, m_set);
    }
  }

} // namespace screenshot::annotate
