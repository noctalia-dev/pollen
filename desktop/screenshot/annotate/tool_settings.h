#pragma once

#include "screenshot/annotate/tools.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace screenshot::annotate {

  // The annotator's tool choice, per-tool color and width, fill and toolbar spots, and where they persist.
  class ToolSettings {
  public:
    using Setter = std::function<void(std::string_view key, std::string_view value)>;

    // An empty setter keeps the state in memory only.
    explicit ToolSettings(Setter set);

    const AnnotationToolState& state() const noexcept { return m_state; }
    AnnotationTool tool() const noexcept { return m_state.tool; }
    std::unordered_map<std::string, AnnotationPoint>& toolbarPositions() noexcept { return m_state.toolbarPositions; }

    // Takes remembered state, clamping widths into range.
    void replace(const AnnotationToolState& state);
    // Falls back to the brush when the current tool cannot work in `mode`.
    void ensureAvailable(AnnotationMode mode);
    void selectTool(AnnotationTool tool) { m_state.tool = tool; }
    void setColor(AnnotationColor color);
    void adjustWidth(double delta);
    // Returns false for an index outside kAnnotationSizePresets.
    bool applySizePreset(std::size_t index);
    void cycleFill(bool forward);
    void persist() const;

  private:
    AnnotationToolState m_state = defaultAnnotationToolState();
    Setter m_set;
  };

} // namespace screenshot::annotate
