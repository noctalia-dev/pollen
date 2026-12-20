#include "capture/annotation_toolbar.h"

#include "capture/annotation_popovers.h"
#include "capture/screenshot_image.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/separator.h"
#include "ui/style.h"

#include <string>
#include <utility>

namespace capture {
  namespace {

    constexpr float kStrokeButtonSize = 24.0F;
    // The stroke button's dot grows with the S / M / L preset nearest the current width.
    constexpr std::array<float, kAnnotationSizePresets.size()> kStrokeDotSizes = {8.0F, 12.0F, 16.0F};

    struct ToolButtonSpec {
      AnnotationTool tool;
      const char* glyph;
      const char* tooltipKey;
    };

    constexpr std::array<ToolButtonSpec, 12> kToolButtons = {{
        {AnnotationTool::Move, "arrows-move", "bar.annotate.tool-move"},
        {AnnotationTool::Brush, "brush", "bar.annotate.tool-brush"},
        {AnnotationTool::Highlighter, "highlight", "bar.annotate.tool-highlighter"},
        {AnnotationTool::Line, "line", "bar.annotate.tool-line"},
        {AnnotationTool::Arrow, "arrow-up-right", "bar.annotate.tool-arrow"},
        {AnnotationTool::Rectangle, "square", "bar.annotate.tool-rectangle"},
        {AnnotationTool::Circle, "circle", "bar.annotate.tool-circle"},
        {AnnotationTool::Text, "typography", "bar.annotate.tool-text"},
        {AnnotationTool::Numbering, "number", "bar.annotate.tool-numbering"},
        {AnnotationTool::Blur, "blur", "bar.annotate.tool-blur"},
        {AnnotationTool::Eraser, "eraser", "bar.annotate.tool-eraser"},
        {AnnotationTool::Crop, "crop", "bar.annotate.tool-crop"},
    }};

    const char* fillGlyph(AnnotationFillMode mode) {
      switch (mode) {
      case AnnotationFillMode::Off:
        return "bucket-off";
      case AnnotationFillMode::Semi:
        return "bucket-droplet";
      case AnnotationFillMode::Opaque:
        return "bucket";
      }
      return "bucket-off";
    }

    const char* fillTooltipKey(AnnotationFillMode mode) {
      switch (mode) {
      case AnnotationFillMode::Off:
        return "bar.annotate.fill-off";
      case AnnotationFillMode::Semi:
        return "bar.annotate.fill-semi";
      case AnnotationFillMode::Opaque:
        return "bar.annotate.fill-opaque";
      }
      return "bar.annotate.fill-off";
    }

  } // namespace

  std::unique_ptr<Flex> AnnotationToolbar::build(const Actions& actions, const State& state) {
    auto toolbar = ui::row({
        .align = FlexAlign::Center,
        .justify = FlexJustify::Center,
        .gap = Style::spaceSm,
        .paddingV = Style::spaceSm,
        .paddingH = Style::spaceMd,
        .fill = annotationPanelFill(),
        .styleRadius = Style::radiusXl,
        .border = colorSpecFromRole(ColorRole::OutlineVariant),
        .borderWidth = Style::borderWidth,
    });

    const auto addSeparator = [&] {
      return static_cast<Separator*>(toolbar->addChild(
          ui::separator({
              .orientation = SeparatorOrientation::VerticalRule,
              .height = Style::controlHeightSm * 0.6F,
          })
      ));
    };

    const auto addGhostButton = [&](const char* glyph, const char* tooltipKey, std::function<void()> onClick) {
      return static_cast<Button*>(toolbar->addChild(
          ui::button({
              .glyph = std::string(glyph),
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr(tooltipKey),
              .onClick = std::move(onClick),
          })
      ));
    };

    // Grab handle. The press starts the drag; the overlay steers it from the surface-local
    // pointer stream, which the pointer's implicit grab keeps pointed at this overlay.
    Button* dragHandle = addGhostButton("grip-vertical", "bar.annotate.move-toolbar", nullptr);
    dragHandle->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALL_SCROLL);
    dragHandle->setOnPress([onDrag = actions.dragHandle](float /*localX*/, float /*localY*/, bool pressed) {
      onDrag(pressed);
    });
    if (InputArea* dragArea = dragHandle->inputArea(); dragArea != nullptr) {
      dragArea->setOnCancel(actions.dragHandleCancelled);
    }

    // Editor controls lead the bar, keeping Close well away from Done at the trailing end.
    if (Style::closeButtonsEnabled()) {
      addGhostButton("x", "bar.annotate.close", actions.close);
    }
    addSeparator();

    m_undoButton = addGhostButton("arrow-back-up", "bar.annotate.undo", actions.undo);
    m_redoButton = addGhostButton("arrow-forward-up", "bar.annotate.redo", actions.redo);
    addSeparator();

    for (const auto& spec : kToolButtons) {
      m_toolButtons[annotationToolIndex(spec.tool)] = static_cast<Button*>(toolbar->addChild(
          ui::button({
              .glyph = std::string(spec.glyph),
              .selected = state.tools.tool == spec.tool,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr(spec.tooltipKey),
              .onClick = [selectTool = actions.selectTool, tool = spec.tool] { selectTool(tool); },
          })
      ));
    }

    const auto toggle = [&actions](AnnotationPanel panel) {
      return [togglePanel = actions.togglePanel, panel] { togglePanel(panel); };
    };

    // Separators sit before each group; refresh hides the ones whose group is empty.
    m_strokeSeparator = addSeparator();
    m_strokeButton = static_cast<Button*>(toolbar->addChild(
        ui::button({
            .glyph = std::string("circle-filled"),
            .glyphSize = kStrokeDotSizes[kDefaultAnnotationSizePreset],
            .variant = ButtonVariant::Ghost,
            .tooltip = i18n::tr("bar.annotate.stroke"),
            .minWidth = kStrokeButtonSize,
            .minHeight = kStrokeButtonSize,
            .maxWidth = kStrokeButtonSize,
            .maxHeight = kStrokeButtonSize,
            .padding = 0.0F,
            .styleRadius = Style::radiusSm,
            .width = kStrokeButtonSize,
            .height = kStrokeButtonSize,
            .onClick = toggle(AnnotationPanel::Stroke),
        })
    ));
    m_fillButton =
        addGhostButton("bucket-off", "bar.annotate.fill-off", [cycleFill = actions.cycleFill] { cycleFill(true); });
    m_fillButton->setOnRightClick([cycleFill = actions.cycleFill] { cycleFill(false); });

    addSeparator();
    m_zoomButton = addGhostButton("zoom", "bar.annotate.zoom", toggle(AnnotationPanel::Zoom));
    m_cursorButton = addGhostButton("pointer", "bar.annotate.cursor", actions.toggleCursor);
    if (const ScreenshotImage* image = state.screenshot;
        image != nullptr && !image->canToggleCursor() && image->cursorVisible) {
      // Keep the captured-on state visible even when this capture cannot be toggled.
      auto palette = Button::defaultPalette(ButtonVariant::Ghost);
      if (palette.selected.has_value()) {
        palette.disabled.bg = palette.selected->bg;
        palette.disabled.border = palette.selected->border;
      }
      m_cursorButton->setCustomPalette(palette);
    }
    m_freezeButton = addGhostButton("snowflake", "bar.annotate.freeze", actions.freeze);
    m_captureButton = addGhostButton("camera", "bar.annotate.capture", toggle(AnnotationPanel::Capture));

    const auto exportAs = [&actions](AnnotationExport action) {
      return [exportImage = actions.exportImage, action] { exportImage(action); };
    };
    m_exportSeparator = addSeparator();
    m_backdropButton = addGhostButton("background", "bar.annotate.backdrop", toggle(AnnotationPanel::Backdrop));
    m_copyButton = addGhostButton("copy", "bar.annotate.copy", exportAs(AnnotationExport::Copy));
    m_saveButton = addGhostButton("device-floppy", "bar.annotate.save", exportAs(AnnotationExport::Save));
    m_doneButton = static_cast<Button*>(toolbar->addChild(
        ui::button({
            .glyph = std::string("check"),
            .variant = ButtonVariant::Primary,
            .tooltip = i18n::tr("bar.annotate.done"),
            .onClick = exportAs(AnnotationExport::Done),
        })
    ));

    m_root = toolbar.get();
    refresh(state, nullptr);
    return toolbar;
  }

  void AnnotationToolbar::refresh(const State& state, Renderer* renderer) {
    if (m_root == nullptr) {
      return;
    }
    const AnnotationToolState& tools = state.tools;
    const bool frozenOrImage = state.mode != AnnotationMode::Live;
    const bool imageMode = state.mode == AnnotationMode::Image;
    const bool shapeTool = tools.tool == AnnotationTool::Rectangle || tools.tool == AnnotationTool::Circle;

    // A toolbar item that appears or disappears changes the row's extent, and an update-only
    // frame runs no layout pass of its own, so track the flip and re-lay the row below.
    bool needsLayout = false;
    const auto show = [&needsLayout](Node* node, bool visible) {
      needsLayout = showAnnotationNode(node, visible) || needsLayout;
    };

    for (const auto& spec : kToolButtons) {
      Button* button = m_toolButtons[annotationToolIndex(spec.tool)];
      if (button == nullptr) {
        continue;
      }
      show(button, annotationToolAvailable(spec.tool, state.mode));
      button->setSelected(tools.tool == spec.tool);
    }

    show(m_freezeButton, state.mode == AnnotationMode::Live);
    if (m_cursorButton != nullptr) {
      const ScreenshotImage* image = state.screenshot;
      const bool available = image != nullptr && image->canToggleCursor();
      m_cursorButton->setSelected(image != nullptr && (available ? state.cursorVisible : image->cursorVisible));
      m_cursorButton->setEnabled(available);
      if (m_cursorTooltip != state.cursorTooltipKey) {
        m_cursorButton->setTooltip(i18n::tr(state.cursorTooltipKey));
        m_cursorTooltip = state.cursorTooltipKey;
      }
      // Keep disabled controls hoverable. Button guards activation; consume the press
      // rather than letting it fall through to the annotation canvas underneath.
      if (InputArea* area = m_cursorButton->inputArea(); area != nullptr) {
        area->setEnabled(true);
        area->setFocusable(available);
        area->setCursorShape(
            available ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT
        );
      }
    }

    // Move and Crop carry no stroke, so the stroke group (and its separator) has nothing to act on.
    const bool sizedTool = annotationToolUsesSize(tools.tool);
    show(m_strokeSeparator, sizedTool);
    show(m_strokeButton, sizedTool);
    if (m_strokeButton != nullptr && sizedTool) {
      m_strokeButton->setSelected(state.openPanel == AnnotationPanel::Stroke);
      // The face is the tool color, neutral for tools that ignore color, with a dot sized by
      // the nearest S / M / L preset.
      std::optional<AnnotationColor> faceColor;
      if (annotationToolUsesColor(tools.tool)) {
        faceColor = tools.color[annotationToolIndex(tools.tool)];
      }
      const std::size_t facePreset = nearestAnnotationSizePreset(tools, tools.tool);
      if (faceColor != m_strokeFaceColor || m_strokeFacePreset != facePreset) {
        m_strokeButton->setCustomPalette(
            faceColor.has_value() ? annotationSwatchPalette(*faceColor) : Button::defaultPalette(ButtonVariant::Ghost)
        );
        m_strokeButton->setGlyphSize(kStrokeDotSizes[facePreset]);
        m_strokeFaceColor = faceColor;
        m_strokeFacePreset = facePreset;
        needsLayout = true;
      }
    }
    show(m_fillButton, shapeTool);
    if (m_fillButton != nullptr) {
      m_fillButton->setSelected(tools.fill != AnnotationFillMode::Off);
      // The glyph carries the state as well as the highlight: a struck-through bucket reads
      // as off, a droplet bucket as semi, and a full bucket as opaque.
      if (m_fillGlyphMode != tools.fill) {
        m_fillButton->setGlyph(fillGlyph(tools.fill));
        m_fillButton->setTooltip(i18n::tr(fillTooltipKey(tools.fill)));
        m_fillGlyphMode = tools.fill;
        needsLayout = true;
      }
    }

    show(m_backdropButton, imageMode);
    if (m_backdropButton != nullptr) {
      m_backdropButton->setSelected(state.openPanel == AnnotationPanel::Backdrop);
    }
    if (m_zoomButton != nullptr) {
      m_zoomButton->setSelected(state.openPanel == AnnotationPanel::Zoom);
    }
    if (m_captureButton != nullptr) {
      m_captureButton->setSelected(state.openPanel == AnnotationPanel::Capture);
    }

    show(m_exportSeparator, frozenOrImage);
    show(m_copyButton, frozenOrImage);
    show(m_saveButton, frozenOrImage);
    show(m_doneButton, imageMode);

    if (m_undoButton != nullptr) {
      m_undoButton->setEnabled(state.canUndo);
    }
    if (m_redoButton != nullptr) {
      m_redoButton->setEnabled(state.canRedo);
    }

    if (needsLayout && renderer != nullptr) {
      m_root->layout(*renderer);
    }
  }

  const Button* AnnotationToolbar::anchor(AnnotationPanel panel) const noexcept {
    switch (panel) {
    case AnnotationPanel::Stroke:
      return m_strokeButton;
    case AnnotationPanel::Zoom:
      return m_zoomButton;
    case AnnotationPanel::Capture:
      return m_captureButton;
    case AnnotationPanel::Backdrop:
    case AnnotationPanel::None:
      break;
    }
    return nullptr;
  }

} // namespace capture
