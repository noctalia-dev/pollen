#pragma once

#include "screenshot/annotate/tools.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>

class Button;
class Flex;
class Renderer;
class Separator;

namespace screenshot {
  struct CapturedImage;
}

namespace screenshot::annotate {

  // The annotator's floating tool row: editor controls, tools, the stroke and fill group, view and
  // capture buttons, and the export group. It shows what the overlay state allows and reports
  // clicks through `Actions`; where it sits is the overlay's business.
  class Toolbar {
  public:
    struct Actions {
      // The grab handle: pressed or released, and a cancelled grab.
      std::function<void(bool pressed)> dragHandle;
      std::function<void()> dragHandleCancelled;
      std::function<void()> close;
      std::function<void()> undo;
      std::function<void()> redo;
      std::function<void(AnnotationTool)> selectTool;
      std::function<void(AnnotationPanel)> togglePanel;
      std::function<void(bool forward)> cycleFill;
      std::function<void()> toggleCursor;
      std::function<void()> freeze;
      std::function<void(AnnotationExport)> exportImage;
    };

    struct State {
      AnnotationMode mode = AnnotationMode::Live;
      const AnnotationToolState& tools;
      AnnotationPanel openPanel = AnnotationPanel::None;
      // The capture behind this output, if any.
      const CapturedImage* screenshot = nullptr;
      bool cursorVisible = false;
      const char* cursorTooltipKey = nullptr;
      bool canUndo = false;
      bool canRedo = false;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(const Actions& actions, const State& state);
    void refresh(const State& state, Renderer* renderer);

    [[nodiscard]] Flex* root() const noexcept { return m_root; }
    // The button a popover drops from, or null for panels without one.
    [[nodiscard]] const Button* anchor(AnnotationPanel panel) const noexcept;

  private:
    Flex* m_root = nullptr;
    std::array<Button*, kAnnotationToolCount> m_toolButtons{};
    Button* m_strokeButton = nullptr;
    Button* m_fillButton = nullptr;
    Button* m_freezeButton = nullptr;
    Button* m_cursorButton = nullptr;
    Button* m_undoButton = nullptr;
    Button* m_redoButton = nullptr;
    Button* m_copyButton = nullptr;
    Button* m_saveButton = nullptr;
    Button* m_doneButton = nullptr;
    Separator* m_strokeSeparator = nullptr;
    Separator* m_exportSeparator = nullptr;
    Button* m_backdropButton = nullptr;
    Button* m_zoomButton = nullptr;
    Button* m_captureButton = nullptr;
    // Glyph state, so a mark only moves (and forces a relayout) when it really changed.
    // Stroke button face; an empty preset means it is not painted yet.
    std::optional<AnnotationColor> m_strokeFaceColor;
    std::optional<std::size_t> m_strokeFacePreset;
    AnnotationFillMode m_fillGlyphMode = AnnotationFillMode::Off;
    const char* m_cursorTooltip = nullptr;
  };

} // namespace screenshot::annotate
