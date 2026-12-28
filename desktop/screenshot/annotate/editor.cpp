#include "screenshot/annotate/editor.h"

#include "core/deferred_call.h"
#include "core/input/key_modifiers.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "screenshot/annotate/blur.h"
#include "screenshot/annotate/export.h"
#include "screenshot/annotate/keymap.h"
#include "screenshot/annotate/output_surface.h"
#include "screenshot/annotate/view_transform.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/controls/flex.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>
#include <wayland-client-protocol.h>

namespace screenshot::annotate {
  namespace {

    constexpr Logger kLog("annotate");

    // Zoom multiplier applied per Ctrl+wheel notch.
    constexpr double kWheelZoomStep = 1.25;
    // Zoom multiplier per toolbar zoom-in / zoom-out click.
    constexpr double kToolbarZoomStep = 1.5;

  } // namespace

  Editor::Editor(Host host)
      : m_host(std::move(host)), m_tools(m_host.setState),
        m_gesture([this](OutputSurface& inst) { redrawActive(inst); }), m_text([this](OutputSurface& inst) {
          m_gesture.reset();
          redrawActive(inst);
          inst.layer().requestUpdateOnly();
        }) {}

  Editor::~Editor() { destroySurfaces(); }

  void Editor::initialize(WaylandConnection& wayland, RenderContext* renderContext) {
    m_wayland = &wayland;
    m_renderContext = renderContext;
  }

  void Editor::setScreenshotBackdrop(const BackdropSettings& backdrop) {
    m_backdrop = backdrop;
    m_backdropEdited = false;
    m_backdropLayoutPadding = m_backdrop.enabled ? std::max(0, m_backdrop.padding) : 0;
  }

  void Editor::setToolState(const AnnotationToolState& state) {
    m_tools.replace(state);
    m_toolbarDock.forgetAll();
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        m_toolbarDock.place(*inst, m_wayland, m_tools.toolbarPositions());
      }
    }
  }

  void Editor::setFrozenScreenshots(std::vector<FrozenOutput> frozen) {
    ++m_viewRevision;
    m_background.setFrozen(std::move(frozen));
    m_tools.ensureAvailable(m_background.mode());
    // The canvas semantics change between Live (full-surface ink) and Frozen (fitted capture),
    // so a view that made sense in one mode must not leak into the other.
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->setView(ViewTransform{}, false);
        applyCanvasView(*inst);
      }
    }
  }

  void Editor::setCursorVisible(bool visible) { m_background.setCursorVisible(visible); }

  bool Editor::cursorVisible() const noexcept {
    const OutputSurface* target = m_instances.empty() ? nullptr : m_instances.front().get();
    for (const auto& inst : m_instances) {
      if (inst != nullptr && inst->pointerInside) {
        target = inst.get();
        break;
      }
    }
    return m_background.cursorShown(target != nullptr ? target->output() : nullptr);
  }

  void Editor::begin() {
    if (m_wayland == nullptr || m_renderContext == nullptr) {
      return;
    }
    destroySurfaces();
    m_background.dropImage();
    m_active = true;
    ensureSurfaces();
    requestFullRefresh();
  }

  void Editor::beginImage(CapturedImage image, wl_output* target) {
    if (m_wayland == nullptr || m_renderContext == nullptr || image.image.width <= 0 || image.image.height <= 0) {
      return;
    }
    destroySurfaces();
    m_documents.clear();
    m_background.setImage(
        std::move(image),
        target != nullptr ? target : (m_wayland->outputs().empty() ? nullptr : m_wayland->outputs().front().output)
    );
    if (m_background.imageOutput() == nullptr) {
      return;
    }
    m_active = true;
    ensureSurfaces();
    requestFullRefresh();
  }

  void Editor::hideForCapture() {
    m_text.commit();
    destroySurfaces();
  }

  void Editor::resumeAfterCapture() {
    if (!m_active) {
      return;
    }
    ensureSurfaces();
    requestFullRefresh();
  }

  void Editor::cancel() {
    const bool wasActive = m_active;
    m_active = false;
    m_gesture.reset();
    closePopovers();
    destroySurfaces();
    m_documents.clear();
    m_background.clear();
    if (wasActive) {
      m_toolbarDock.syncSaved(m_wayland, m_tools.toolbarPositions());
      m_tools.persist();
      if (m_backdropEdited && m_host.backdropChanged) {
        m_host.backdropChanged(m_backdrop);
      }
      m_backdropEdited = false;
      if (m_host.closed) {
        m_host.closed();
      }
    }
  }

  void Editor::onOutputChange() {
    if (!m_active) {
      return;
    }
    m_toolbarDock.syncSaved(m_wayland, m_tools.toolbarPositions());
    if (m_text.surface() != nullptr && m_wayland->outputs().find(m_text.surface()->output()) == nullptr) {
      m_text.cancel();
    }
    const auto outputGone = [this](const auto& entry) { return m_wayland->outputs().find(entry.first) == nullptr; };
    m_toolbarDock.forgetMissingOutputs(*m_wayland);
    std::erase_if(m_documents, outputGone);
    if (m_background.mode() == AnnotationMode::Image) {
      if (m_wayland->outputs().find(m_background.imageOutput()) == nullptr) {
        DeferredCall::callLater([this] { cancel(); });
      }
      return;
    }
    if (!m_instances.empty() && !surfacesMatchOutputs()) {
      destroySurfaces();
      ensureSurfaces();
      requestRedrawAll();
    }
  }

  bool Editor::surfacesMatchOutputs() const {
    if (m_wayland == nullptr) {
      return m_instances.empty();
    }
    if (m_background.mode() == AnnotationMode::Image) {
      return m_instances.size() == 1 && m_instances.front()->output() == m_background.imageOutput();
    }
    const auto& outputs = m_wayland->outputs();
    if (m_instances.size() != outputs.size()) {
      return false;
    }
    for (std::size_t i = 0; i < outputs.size(); ++i) {
      if (m_instances[i] == nullptr || m_instances[i]->output() != outputs[i].output) {
        return false;
      }
    }
    return true;
  }

  void Editor::ensureSurfaces() {
    if (m_wayland == nullptr || m_renderContext == nullptr || !m_active) {
      return;
    }
    if (!m_instances.empty() && surfacesMatchOutputs()) {
      return;
    }
    destroySurfaces();

    for (const auto& output : m_wayland->outputs()) {
      if (output.output == nullptr || output.logicalWidth <= 0 || output.logicalHeight <= 0) {
        continue;
      }
      if (m_background.mode() == AnnotationMode::Image && output.output != m_background.imageOutput()) {
        continue;
      }
      auto inst = std::make_unique<OutputSurface>(*m_wayland, m_renderContext, output, [this](OutputSurface& surface) {
        prepareFrame(surface);
      });
      if (!inst->initialize()) {
        kLog.warn("failed to initialize annotation overlay on {}", output.connectorName);
        continue;
      }
      m_documents.try_emplace(output.output);
      m_instances.push_back(std::move(inst));
    }
  }

  void Editor::destroySurfaces() {
    m_text.reset();
    // A gesture cut short by the teardown (Freeze mid-drag, an output going away) has a
    // snapshot pushed and a half-drawn annotation appended; roll it back rather than leave the
    // document with an interaction nobody can close.
    if (m_gesture.active()) {
      documentFor(*m_gesture.surface()).discardInteraction();
    }
    if (!m_instances.empty()) {
      // A tooltip is an xdg_popup on one of these layer surfaces and must not outlive it.
      TooltipManager::instance().forceDestroy();
    }
    m_instances.clear();
    m_gesture.reset();
    m_panInstance = nullptr;
    m_toolbarDock.endDrag();
    clearBlurCache();
  }

  std::uint64_t Editor::contentRevision() const noexcept {
    std::uint64_t generations = 0;
    for (const auto& [output, document] : m_documents) {
      generations += document.generation();
    }
    return (m_viewRevision << 32U) + generations;
  }

  Document& Editor::documentFor(const OutputSurface& instance) {
    return m_documents.try_emplace(instance.output()).first->second;
  }

  OutputSurface* Editor::instanceForSurface(const void* surface) {
    for (auto& inst : m_instances) {
      if (inst != nullptr && inst->layer().wlSurface() == surface) {
        return inst.get();
      }
    }
    return nullptr;
  }

  OutputSurface* Editor::exportTarget() {
    for (auto& inst : m_instances) {
      if (inst != nullptr && inst->pointerInside) {
        return inst.get();
      }
    }
    return m_instances.empty() ? nullptr : m_instances.front().get();
  }

  // Ink lives in GL textures the prepare-frame callback fills, and that callback only runs for
  // an update request; a plain redraw would present the previous frame's textures unchanged.
  void Editor::requestRedrawAll() {
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->layer().requestUpdateOnly();
      }
    }
  }

  void Editor::requestFullRefresh() {
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->layer().requestLayout();
        inst->layer().requestUpdateOnly();
      }
    }
  }

  void Editor::abortWithError(const std::string& message) {
    if (!m_active) {
      return;
    }
    m_active = false;
    kLog.warn("aborting annotation overlay: {}", message);
    auto onFailure = m_host.failure;
    DeferredCall::callLater([this, onFailure, message] {
      m_active = true; // cancel() only fires the closed callback for an active overlay
      cancel();
      if (onFailure) {
        onFailure(message);
      }
    });
  }

  void Editor::applyCanvasView(OutputSurface& inst) {
    inst.applyView(documentFor(inst).crop());
    if (m_text.surface() == &inst) {
      m_text.syncInputState();
    }
  }

  void Editor::zoomViewTo(OutputSurface& inst, double anchorX, double anchorY, double factor) {
    inst.zoomAt(anchorX, anchorY, factor);
    applyCanvasView(inst);
  }

  void Editor::zoomViewByButton(OutputSurface& inst, double factor) {
    inst.zoomByStep(factor);
    applyCanvasView(inst);
  }

  void Editor::resetView(OutputSurface& inst) {
    inst.setView(ViewTransform{}, true);
    applyCanvasView(inst);
  }

  void Editor::buildScene(OutputSurface& inst) {
    Renderer& renderer = inst.layer().renderTarget().renderer();
    UiPhaseScope layoutPhase(UiPhase::Layout);

    Node& root = inst.beginScene(renderer);
    auto* instPtr = &inst;

    // The toolbar is measured first because the Image-mode canvas centers below it.
    auto toolbar = inst.toolbar.build(toolbarActions(inst), toolbarState(inst));
    m_toolbarDock.place(inst, m_wayland, m_tools.toolbarPositions());
    toolbar->layout(renderer);
    auto backdropPanel =
        inst.backdropPanel.build(m_backdrop, [this](const BackdropPanel::Edit& edit) { editBackdrop(edit); });
    inst.backdropPanel.refresh(m_backdrop, backdropPanelOpen(), nullptr);
    backdropPanel->layout(renderer);
    auto strokePanel = inst.strokePanel.build({
        .setColor =
            [this](AnnotationColor color) {
              m_tools.setColor(color);
              toolsRestyled();
            },
        .applySizePreset =
            [this](std::size_t index) {
              if (m_tools.applySizePreset(index)) {
                toolsRestyled();
              }
            },
        .adjustWidth =
            [this](double delta) {
              m_tools.adjustWidth(delta);
              toolsRestyled();
            },
    });
    inst.strokePanel.refresh(m_tools.state(), m_openPanel == AnnotationPanel::Stroke, nullptr);
    strokePanel->layout(renderer);
    auto zoomPanel = inst.zoomPanel.build({
        .zoomOut = [this, instPtr] { zoomViewByButton(*instPtr, 1.0 / kToolbarZoomStep); },
        .zoomIn = [this, instPtr] { zoomViewByButton(*instPtr, kToolbarZoomStep); },
        .reset = [this, instPtr] { resetView(*instPtr); },
    });
    inst.zoomPanel.refresh(inst.view().zoom, m_openPanel == AnnotationPanel::Zoom, nullptr);
    zoomPanel->layout(renderer);
    auto capturePanel = inst.capturePanel.build({
        .captureRegion = [this] { requestCaptureRegion(); },
        .captureWindow = [this] { requestCaptureWindow(); },
    });
    inst.capturePanel.refresh(m_openPanel == AnnotationPanel::Capture, nullptr);
    capturePanel->layout(renderer);
    m_toolbarDock.place(inst, m_wayland, m_tools.toolbarPositions());
    inst.layoutCanvas(m_background.fittedImage(), m_backdropLayoutPadding);

    if (!inst.layers().allocate(renderer)) {
      inst.dropScene();
      abortWithError(i18n::tr("bar.screenshot.overlay-alloc-failed"));
      return;
    }

    auto canvas = inst.buildCanvas(
        renderer, m_background.background(inst.output()), m_background.mode() == AnnotationMode::Image
    );
    canvas->setOnPress([this, instPtr](const InputArea::PointerData& data) {
      if (data.button != BTN_LEFT) {
        return;
      }
      onCanvasPress(*instPtr, static_cast<double>(data.localX), static_cast<double>(data.localY), data.pressed);
    });
    canvas->setOnMotion([this, instPtr](const InputArea::PointerData& data) {
      onCanvasMotion(*instPtr, static_cast<double>(data.localX), static_cast<double>(data.localY));
    });
    canvas->setOnCancel([this] { m_panInstance = nullptr; });
    // Ctrl+wheel zooms the capture around the pointer; InputArea quantizes the stream into steps.
    canvas->setOnAxisHandler([this, instPtr](const InputArea::PointerData& data) {
      const std::uint32_t modifiers = m_wayland != nullptr ? m_wayland->keyboardModifiers() : 0;
      if ((modifiers & KeyMod::Ctrl) == 0 || data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
        return false;
      }
      if (const float steps = data.scrollSteps(); steps != 0.0F) {
        // Scroll-up (negative steps) zooms in, matching image-editor convention.
        zoomViewTo(
            *instPtr, static_cast<double>(data.localX), static_cast<double>(data.localY),
            std::pow(kWheelZoomStep, -static_cast<double>(steps))
        );
      }
      return true;
    });

    root.addChild(std::move(canvas));
    root.addChild(std::move(toolbar));
    root.addChild(std::move(backdropPanel));
    root.addChild(std::move(strokePanel));
    root.addChild(std::move(zoomPanel));
    root.addChild(std::move(capturePanel));

    inst.finishScene(documentFor(inst).crop(), [this] { return m_toolbarDock.dragging(); });
    if (m_text.surface() == &inst) {
      m_text.syncInputState();
    }
    if (m_gesture.activeOn(inst)) {
      redrawActive(inst);
    }
  }

  void Editor::prepareFrame(OutputSurface& inst) {
    if (!m_active || m_renderContext == nullptr) {
      return;
    }
    const auto width = inst.layer().width();
    const auto height = inst.layer().height();
    if (width == 0 || height == 0) {
      return;
    }

    // A surface whose EGL context cannot be made current would paint nothing while still
    // eating input, so tear down and report instead of spinning.
    if (!m_renderContext->makeCurrent(inst.layer().renderTarget())) {
      abortWithError(i18n::tr("bar.screenshot.overlay-alloc-failed"));
      return;
    }
    Renderer& renderer = inst.layer().renderTarget().renderer();

    if (!inst.sceneCurrent()) {
      buildScene(inst);
      if (inst.sceneRoot() == nullptr) {
        return;
      }
    }

    Document& doc = documentFor(inst);
    // Toggling the cursor swaps the whole backdrop, and Blur samples it, so both re-upload.
    inst.swapBackground(renderer, m_background.background(inst.output()));

    const bool gestureHere = m_gesture.activeOn(inst);
    if (inst.layers().committedStale(doc.generation(), gestureHere)) {
      inst.layers().redrawCommitted(doc, m_gesture.movingIndex(inst));
    }
    if (inst.layers().activeRedrawPending()) {
      redrawActive(inst, inst.layers().pendingActiveBounds());
    }
    inst.layers().uploadDirty(renderer);
    if (m_background.mode() == AnnotationMode::Image) {
      inst.updateBackdropPreview(renderer, resolveBackdrop(m_backdrop));
    }
    refreshToolbar(inst, &renderer);
  }

  Toolbar::Actions Editor::toolbarActions(OutputSurface& inst) {
    auto* instPtr = &inst;
    return {
        .dragHandle =
            [this, instPtr](bool pressed) {
              if (pressed) {
                m_toolbarDock.beginDrag(*instPtr);
              } else {
                m_toolbarDock.endDrag(instPtr);
              }
            },
        .dragHandleCancelled = [this, instPtr] { m_toolbarDock.endDrag(instPtr); },
        .close = [this] { closeOverlay(); },
        .undo = [this] { undo(); },
        .redo = [this] { redo(); },
        .selectTool = [this](AnnotationTool tool) { selectTool(tool); },
        .togglePanel = [this](AnnotationPanel panel) { togglePanel(panel); },
        .cycleFill = [this](bool forward) { cycleFill(forward); },
        .toggleCursor = [this, instPtr] { toggleCursor(instPtr); },
        .freeze = [this] { requestFreeze(); },
        .exportImage = [this](AnnotationExport action) { requestExport(action); },
    };
  }

  Toolbar::State Editor::toolbarState(const OutputSurface& inst) {
    const Document& doc = documentFor(inst);
    return {
        .mode = m_background.mode(),
        .tools = m_tools.state(),
        .openPanel = m_openPanel,
        .screenshot = m_background.screenshot(inst.output()),
        .cursorVisible = m_background.cursorVisible(),
        .cursorTooltipKey = m_background.cursorTooltipKey(inst.output()),
        .canUndo = doc.canUndo(),
        .canRedo = doc.canRedo(),
    };
  }

  void Editor::refreshToolbar(OutputSurface& inst, Renderer* renderer) {
    if (inst.toolbar.root() == nullptr) {
      return;
    }
    inst.toolbar.refresh(toolbarState(inst), renderer);
    inst.backdropPanel.refresh(m_backdrop, backdropPanelOpen(), renderer);
    inst.strokePanel.refresh(m_tools.state(), m_openPanel == AnnotationPanel::Stroke, renderer);
    inst.zoomPanel.refresh(inst.view().zoom, m_openPanel == AnnotationPanel::Zoom, renderer);
    inst.capturePanel.refresh(m_openPanel == AnnotationPanel::Capture, renderer);
    m_toolbarDock.place(inst, m_wayland, m_tools.toolbarPositions());
  }

  // The active layer shows the gesture's annotation, with the text preedit and caret while editing.
  void Editor::redrawActive(OutputSurface& inst, std::optional<AnnotationRect> changedBounds) {
    const Annotation* target = nullptr;
    std::optional<Annotation> preview;
    std::optional<AnnotationRect> caret;
    if (m_gesture.activeOn(inst)) {
      target = m_gesture.target(documentFor(inst));
      if (target != nullptr && m_text.surface() == &inst) {
        TextEdit::Display display = m_text.display(*target);
        if (display.preview.has_value()) {
          preview = std::move(display.preview);
          target = &*preview;
        }
        caret = display.caret;
      }
    }
    inst.layers().paintActive(target, caret, changedBounds);
  }

  void Editor::updateCropVisuals(OutputSurface& inst) { inst.updateCropVisuals(documentFor(inst).crop()); }

  bool Editor::onPointerEvent(const PointerEvent& event) {
    if (!m_active) {
      return false;
    }

    OutputSurface* target = instanceForSurface(event.surface);
    if (target == nullptr) {
      for (auto& inst : m_instances) {
        if (inst != nullptr && inst->pointerInside) {
          target = inst.get();
          break;
        }
      }
    }
    if (target == nullptr) {
      return false;
    }

    const bool onTarget = event.surface != nullptr && event.surface == target->layer().wlSurface();

    if (event.type != PointerEvent::Type::Leave) {
      m_toolbarDock.trackPointer(event.sx, event.sy);
    }

    const bool dragging = m_toolbarDock.dragging();
    const bool handled = target->dispatchPointer(event, onTarget, dragging);
    if (handled && dragging && event.type == PointerEvent::Type::Motion) {
      m_toolbarDock.dragTo(event.sx, event.sy, m_wayland, m_tools.toolbarPositions());
    }
    return handled;
  }

  void Editor::onCanvasPress(OutputSurface& inst, double localX, double localY, bool pressed) {
    if (!pressed) {
      if (m_panInstance != nullptr) {
        m_panInstance = nullptr;
        return;
      }
      finishGesture();
      return;
    }

    // Ctrl+drag pans the capture view instead of drawing.
    const std::uint32_t pressModifiers = m_wayland != nullptr ? m_wayland->keyboardModifiers() : 0;
    if ((pressModifiers & KeyMod::Ctrl) != 0) {
      if (m_openPanel == AnnotationPanel::Stroke) {
        m_openPanel = AnnotationPanel::None;
        requestRedrawAll();
      }
      m_panInstance = &inst;
      inst.beginPan(localX, localY);
      return;
    }

    // Drawing dismisses the stroke, zoom, and capture popovers; the press still starts the mark.
    if (closePopovers()) {
      requestRedrawAll();
    }

    // A fresh press elsewhere ends an open text edit before starting anything new.
    m_text.commit();

    const AnnotationPoint point = inst.toCanvas(localX, localY);
    if (point.x < 0.0 || point.y < 0.0 || point.x > inst.canvasRect().width || point.y > inst.canvasRect().height) {
      return;
    }

    Document& doc = documentFor(inst);
    const auto textIndex = m_gesture.press(inst, doc, m_tools.state(), m_renderContext->fontFamilies().regular, point);
    if (textIndex.has_value()) {
      m_text.begin(inst, doc, *textIndex, m_wayland->textInputService());
      redrawActive(inst);
    }
  }

  void Editor::onCanvasMotion(OutputSurface& inst, double localX, double localY) {
    if (m_panInstance == &inst) {
      inst.panTo(localX, localY);
      applyCanvasView(inst);
      return;
    }
    if (!m_gesture.activeOn(inst)) {
      return;
    }
    // A held Shift never produces a key event, so the constraint reads the seat's live state.
    const std::uint32_t modifiers = m_wayland != nullptr ? m_wayland->keyboardModifiers() : 0;
    m_gesture.motion(
        inst, documentFor(inst), m_tools.state(), inst.toCanvas(localX, localY), (modifiers & KeyMod::Shift) != 0
    );
  }

  void Editor::finishGesture() {
    // Releasing the button keeps the caret; Return or Escape ends the edit.
    if (!m_gesture.active() || m_text.active()) {
      return;
    }
    m_gesture.release(documentFor(*m_gesture.surface()), m_tools.state());
  }

  bool Editor::onKeyboardEvent(const KeyboardEvent& event) {
    if (!m_active || m_wayland == nullptr) {
      return false;
    }
    // An older exclusive panel such as the launcher can keep the keyboard under the editor; the
    // keys still belong to the editor, on the instance the export would use.
    OutputSurface* keyboardInst = instanceForSurface(m_wayland->lastKeyboardSurface());
    if (keyboardInst == nullptr) {
      keyboardInst = exportTarget();
    }
    if (keyboardInst == nullptr) {
      return false;
    }

    // A focused backdrop value box takes the keyboard; Escape hands focus back to the canvas, which
    // commits the box like clicking elsewhere.
    if (keyboardInst->backdropPanel.inputFocused(keyboardInst->input())) {
      keyboardInst->sendKeyToFocusedInput(event);
      return true;
    }

    if (!event.pressed) {
      return false;
    }

    if (m_text.active()) {
      return m_text.handleKey(event);
    }

    if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      if (closePopovers()) {
        requestRedrawAll();
        return true;
      }
      if (m_gesture.active()) {
        m_gesture.cancel(documentFor(*m_gesture.surface()));
        return true;
      }
      if (OutputSurface* inst = exportTarget(); inst != nullptr && documentFor(*inst).crop().has_value()) {
        Document& doc = documentFor(*inst);
        doc.setCrop(std::nullopt);
        inst->layers().markCommittedCurrent(doc.generation());
        updateCropVisuals(*inst);
        inst->layer().requestUpdateOnly();
        return true;
      }
      closeOverlay();
      return true;
    }

    const auto command = annotationKeyCommand(event.sym, event.modifiers);
    if (!command.has_value()) {
      return false;
    }
    switch (command->action) {
    case AnnotationKeyAction::SelectTool:
      selectTool(command->tool);
      return true;
    case AnnotationKeyAction::CycleFill:
      cycleFill();
      return true;
    case AnnotationKeyAction::Freeze:
      requestFreeze();
      return true;
    case AnnotationKeyAction::ToggleCursor:
      toggleCursor();
      return true;
    case AnnotationKeyAction::Color:
      if (!annotationToolUsesColor(m_tools.tool())) {
        return false;
      }
      m_tools.setColor(kAnnotationSwatches[command->swatch].color);
      toolsRestyled();
      return true;
    case AnnotationKeyAction::Thinner:
      m_tools.adjustWidth(-1.0);
      toolsRestyled();
      return true;
    case AnnotationKeyAction::Thicker:
      m_tools.adjustWidth(1.0);
      toolsRestyled();
      return true;
    case AnnotationKeyAction::ResetView:
      resetView(*keyboardInst);
      return true;
    case AnnotationKeyAction::ZoomOut:
      zoomViewByButton(*keyboardInst, 1.0 / kToolbarZoomStep);
      return true;
    case AnnotationKeyAction::ZoomIn:
      zoomViewByButton(*keyboardInst, kToolbarZoomStep);
      return true;
    case AnnotationKeyAction::CaptureRegion:
      requestCaptureRegion();
      return true;
    case AnnotationKeyAction::CaptureWindow:
      requestCaptureWindow();
      return true;
    case AnnotationKeyAction::Undo:
      undo();
      return true;
    case AnnotationKeyAction::Redo:
      redo();
      return true;
    case AnnotationKeyAction::Copy:
      requestExport(AnnotationExport::Copy);
      return true;
    case AnnotationKeyAction::Save:
      requestExport(AnnotationExport::Save);
      return true;
    case AnnotationKeyAction::Done:
      if (m_background.mode() != AnnotationMode::Image) {
        return false;
      }
      requestExport(AnnotationExport::Done);
      return true;
    }
    return false;
  }

  void Editor::selectTool(AnnotationTool tool) {
    m_text.commit();
    if (m_gesture.active()) {
      return;
    }
    if (!annotationToolAvailable(tool, m_background.mode())) {
      return;
    }
    m_tools.selectTool(tool);
    // The stroke button hides for tools without a stroke; its popover goes with it.
    if (!annotationToolUsesSize(tool) && m_openPanel == AnnotationPanel::Stroke) {
      m_openPanel = AnnotationPanel::None;
    }
    requestRedrawAll();
  }

  void Editor::restyleText() {
    const std::size_t text = annotationToolIndex(AnnotationTool::Text);
    m_text.restyle(m_tools.state().width[text], m_tools.state().color[text]);
  }

  void Editor::toolsRestyled() {
    restyleText();
    requestRedrawAll();
  }

  void Editor::cycleFill(bool forward) {
    m_text.commit();
    m_tools.cycleFill(forward);
    requestRedrawAll();
  }

  void Editor::undo() {
    m_text.commit();
    if (m_gesture.active()) {
      return;
    }
    OutputSurface* inst = exportTarget();
    if (inst == nullptr || !documentFor(*inst).undo()) {
      return;
    }
    inst->layers().invalidateCommitted();
    updateCropVisuals(*inst);
    inst->layer().requestUpdateOnly();
  }

  void Editor::redo() {
    m_text.commit();
    if (m_gesture.active()) {
      return;
    }
    OutputSurface* inst = exportTarget();
    if (inst == nullptr || !documentFor(*inst).redo()) {
      return;
    }
    inst->layers().invalidateCommitted();
    updateCropVisuals(*inst);
    inst->layer().requestUpdateOnly();
  }

  void Editor::requestFreeze() {
    m_text.commit();
    if (!m_active || m_background.mode() != AnnotationMode::Live) {
      return;
    }
    if (!m_host.freeze) {
      return;
    }
    auto onFreeze = m_host.freeze;
    DeferredCall::callLater([onFreeze] { onFreeze(); });
  }

  void Editor::requestCaptureRegion() {
    if (!m_active || !m_host.captureRegion) {
      return;
    }
    auto onCaptureRegion = m_host.captureRegion;
    DeferredCall::callLater([onCaptureRegion] { onCaptureRegion(); });
  }

  void Editor::requestCaptureWindow() {
    if (!m_active || !m_host.captureWindow) {
      return;
    }
    // A failed window capture keeps the editor open, so do not leave the popover behind.
    if (m_openPanel == AnnotationPanel::Capture) {
      m_openPanel = AnnotationPanel::None;
      requestRedrawAll();
    }
    auto onCaptureWindow = m_host.captureWindow;
    DeferredCall::callLater([onCaptureWindow] { onCaptureWindow(); });
  }

  void Editor::toggleCursor(OutputSurface* instance) {
    if (!m_active) {
      return;
    }
    if (instance == nullptr) {
      instance = exportTarget();
    }
    if (instance == nullptr) {
      return;
    }
    const CapturedImage* image = m_background.screenshot(instance->output());
    if (image == nullptr || !image->canToggleCursor()) {
      if (m_host.feedback) {
        const std::string message = i18n::tr(m_background.cursorTooltipKey(instance->output()));
        auto onFeedback = m_host.feedback;
        DeferredCall::callLater([onFeedback, message] { onFeedback(message); });
      }
      return;
    }
    m_text.commit();
    m_background.setCursorVisible(!m_background.cursorVisible());
    ++m_viewRevision;
    requestRedrawAll();
  }

  void Editor::requestExport(AnnotationExport action) {
    if (!m_active || m_background.mode() == AnnotationMode::Live) {
      return;
    }
    m_text.commit();
    OutputSurface* inst = exportTarget();
    if (inst == nullptr) {
      return;
    }
    const RgbaImage* bg = m_background.background(inst->output());
    if (bg == nullptr) {
      if (m_host.failure) {
        m_host.failure(i18n::tr("bar.screenshot.annotate-export-failed"));
      }
      return;
    }

    RgbaImage image = composeExport(*bg, inst->canvasRect().width, inst->canvasRect().height, documentFor(*inst));
    if (image.rgba.empty()) {
      if (m_host.failure) {
        m_host.failure(i18n::tr("bar.screenshot.annotate-export-failed"));
      }
      return;
    }
    const bool accepted = !m_host.exportImage || m_host.exportImage(std::move(image), action);
    if (accepted && action == AnnotationExport::Done) {
      closeOverlay();
    }
  }

  void Editor::closeOverlay() {
    if (!m_active) {
      return;
    }
    DeferredCall::callLater([this] { cancel(); });
  }

  bool Editor::backdropPanelOpen() const {
    return m_openPanel == AnnotationPanel::Backdrop && m_background.mode() == AnnotationMode::Image;
  }

  void Editor::togglePanel(AnnotationPanel panel) {
    m_openPanel = m_openPanel == panel ? AnnotationPanel::None : panel;
    requestRedrawAll();
  }

  // Drawing, Escape and closing dismiss the toolbar popovers; the backdrop panel stays open.
  bool Editor::closePopovers() {
    if (m_openPanel == AnnotationPanel::None || m_openPanel == AnnotationPanel::Backdrop) {
      return false;
    }
    m_openPanel = AnnotationPanel::None;
    return true;
  }

  void Editor::editBackdrop(const std::function<void(BackdropSettings&)>& edit) {
    edit(m_backdrop);
    m_backdropEdited = true;
    ++m_viewRevision;
    requestRedrawAll();
  }

} // namespace screenshot::annotate
