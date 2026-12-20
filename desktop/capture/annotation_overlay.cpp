#include "capture/annotation_overlay.h"

#include "capture/annotation_backdrop_panel.h"
#include "capture/annotation_backdrop_preview.h"
#include "capture/annotation_popovers.h"
#include "capture/annotation_raster.h"
#include "capture/annotation_surface.h"
#include "capture/annotation_toolbar.h"
#include "capture/annotation_view.h"
#include "core/deferred_call.h"
#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/animation/animation_manager.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/core/texture_manager.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "render/scene/node.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/controls/segmented.h"
#include "ui/controls/separator.h"
#include "ui/controls/slider.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cairo.h>
#include <cmath>
#include <format>
#include <limits>
#include <linux/input-event-codes.h>
#include <nlohmann/json.hpp>
#include <utility>

namespace capture {
  namespace {

    constexpr Logger kLog("annotate");

    constexpr float kCropDimOpacity = 0.65F;
    constexpr float kCropFrameWidth = 2.0F;
    constexpr float kImageSurroundAlpha = 0.85F;
    constexpr float kSemiFillAlpha = 0.3F;
    constexpr double kMoveHitTolerance = 8.0;
    constexpr double kFreehandMinDistance = 2.5;
    constexpr double kFreehandSimplifyTolerance = 0.75;
    constexpr double kDirtyPadding = 2.0;
    constexpr float kCaretWidth = 2.0F;
    // Zoom multiplier applied per Ctrl+wheel notch.
    constexpr double kWheelZoomStep = 1.25;
    // Zoom multiplier per toolbar zoom-in / zoom-out click.
    constexpr double kToolbarZoomStep = 1.5;

    void appendUtf8(std::string& out, std::uint32_t codepoint) {
      if (codepoint < 0x80U) {
        out.push_back(static_cast<char>(codepoint));
      } else if (codepoint < 0x800U) {
        out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
      } else if (codepoint < 0x10000U) {
        out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
      } else {
        out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
      }
    }

    void popUtf8(std::string& text) {
      while (!text.empty()) {
        const auto byte = static_cast<unsigned char>(text.back());
        text.pop_back();
        if ((byte & 0xC0U) != 0x80U) {
          return;
        }
      }
    }

  } // namespace

  AnnotationOverlay::AnnotationOverlay() = default;

  AnnotationOverlay::~AnnotationOverlay() { destroySurfaces(); }

  void AnnotationOverlay::initialize(WaylandConnection& wayland, RenderContext* renderContext) {
    m_wayland = &wayland;
    m_renderContext = renderContext;
  }

  void AnnotationOverlay::setExportCallback(ExportCallback callback) { m_onExport = std::move(callback); }

  void AnnotationOverlay::setFreezeCallback(FreezeCallback callback) { m_onFreeze = std::move(callback); }

  void AnnotationOverlay::setCaptureRegionCallback(CaptureRegionCallback callback) {
    m_onCaptureRegion = std::move(callback);
  }

  void AnnotationOverlay::setCaptureWindowCallback(CaptureWindowCallback callback) {
    m_onCaptureWindow = std::move(callback);
  }

  void AnnotationOverlay::setClosedCallback(ClosedCallback callback) { m_onClosed = std::move(callback); }

  void AnnotationOverlay::setFailureCallback(FailureCallback callback) { m_onFailure = std::move(callback); }

  void AnnotationOverlay::setFeedbackCallback(FeedbackCallback callback) { m_onFeedback = std::move(callback); }

  void AnnotationOverlay::setStateSetter(StateSetter setter) { m_stateSetter = std::move(setter); }

  void AnnotationOverlay::setBackdropChangedCallback(BackdropChangedCallback callback) {
    m_onBackdropChanged = std::move(callback);
  }

  void AnnotationOverlay::setScreenshotBackdrop(const BackdropConfig& backdrop) {
    m_backdrop = backdrop;
    m_backdropEdited = false;
    m_backdropLayoutPadding = m_backdrop.enabled ? std::max(0, m_backdrop.padding) : 0;
  }

  void AnnotationOverlay::setToolState(const AnnotationToolState& state) {
    m_tools = state;
    for (std::size_t i = 0; i < kAnnotationToolCount; ++i) {
      m_tools.width[i] = clampAnnotationToolWidth(static_cast<AnnotationTool>(i), m_tools.width[i]);
    }
    m_toolbarPositions.clear();
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        positionToolbar(*inst);
      }
    }
  }

  void AnnotationOverlay::setFrozenScreenshots(std::vector<FrozenScreenshot> frozen) {
    ++m_viewRevision;
    m_frozen = std::move(frozen);
    m_mode = m_frozen.empty() ? AnnotationMode::Live : AnnotationMode::Frozen;
    if (!annotationToolAvailable(m_tools.tool, m_mode)) {
      m_tools.tool = AnnotationTool::Brush;
    }
    // The canvas semantics change between Live (full-surface ink) and Frozen (fitted capture),
    // so a view that made sense in one mode must not leak into the other.
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->setView(ViewTransform{}, false);
        applyCanvasView(*inst);
      }
    }
  }

  void AnnotationOverlay::setCursorVisible(bool visible) { m_cursorVisible = visible; }

  bool AnnotationOverlay::cursorVisible() const noexcept {
    if (m_mode == AnnotationMode::Image) {
      return m_image.canToggleCursor() ? m_cursorVisible : m_image.cursorVisible;
    }
    if (m_mode == AnnotationMode::Frozen && !m_instances.empty()) {
      const AnnotationSurface* target = m_instances.front().get();
      for (const auto& inst : m_instances) {
        if (inst != nullptr && inst->pointerInside) {
          target = inst.get();
          break;
        }
      }
      if (target != nullptr) {
        if (const ScreenshotImage* image = screenshot(*target); image != nullptr) {
          return image->canToggleCursor() ? m_cursorVisible : image->cursorVisible;
        }
      }
    }
    return m_cursorVisible;
  }

  void AnnotationOverlay::begin() {
    if (m_wayland == nullptr || m_renderContext == nullptr) {
      return;
    }
    destroySurfaces();
    m_image = ScreenshotImage{};
    m_imageOutput = nullptr;
    m_active = true;
    ensureSurfaces();
    requestFullRefresh();
  }

  void AnnotationOverlay::beginImage(ScreenshotImage image, wl_output* target) {
    if (m_wayland == nullptr || m_renderContext == nullptr || image.image.width <= 0 || image.image.height <= 0) {
      return;
    }
    destroySurfaces();
    m_documents.clear();
    m_frozen.clear();
    m_mode = AnnotationMode::Image;
    m_image = std::move(image);
    if (!m_image.canToggleCursor()) {
      m_cursorVisible = m_image.cursorVisible;
    }
    m_imageOutput =
        target != nullptr ? target : (m_wayland->outputs().empty() ? nullptr : m_wayland->outputs().front().output);
    if (m_imageOutput == nullptr) {
      return;
    }
    m_active = true;
    ensureSurfaces();
    requestFullRefresh();
  }

  void AnnotationOverlay::hideForCapture() {
    commitPendingText();
    destroySurfaces();
  }

  void AnnotationOverlay::resumeAfterCapture() {
    if (!m_active) {
      return;
    }
    ensureSurfaces();
    requestFullRefresh();
  }

  void AnnotationOverlay::cancel() {
    const bool wasActive = m_active;
    m_active = false;
    m_gestureActive = false;
    m_gestureInstance = nullptr;
    m_moveIndex.reset();
    m_cropDragging = false;
    closePopovers();
    destroySurfaces();
    m_documents.clear();
    m_frozen.clear();
    m_image = ScreenshotImage{};
    m_imageOutput = nullptr;
    m_mode = AnnotationMode::Live;
    if (wasActive) {
      persistToolState();
      if (m_backdropEdited && m_onBackdropChanged) {
        m_onBackdropChanged(m_backdrop);
      }
      m_backdropEdited = false;
      if (m_onClosed) {
        m_onClosed();
      }
    }
  }

  void AnnotationOverlay::onOutputChange() {
    if (!m_active) {
      return;
    }
    syncToolbarPositionsForConnectedOutputs();
    if (m_textInstance != nullptr && m_wayland->findOutputByWl(m_textInstance->output()) == nullptr) {
      cancelTextEdit();
    }
    const auto outputGone = [this](const auto& entry) { return m_wayland->findOutputByWl(entry.first) == nullptr; };
    std::erase_if(m_toolbarPositions, outputGone);
    std::erase_if(m_documents, outputGone);
    if (m_mode == AnnotationMode::Image) {
      if (m_wayland->findOutputByWl(m_imageOutput) == nullptr) {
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

  bool AnnotationOverlay::surfacesMatchOutputs() const {
    if (m_wayland == nullptr) {
      return m_instances.empty();
    }
    if (m_mode == AnnotationMode::Image) {
      return m_instances.size() == 1 && m_instances.front()->output() == m_imageOutput;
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

  void AnnotationOverlay::ensureSurfaces() {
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
      if (m_mode == AnnotationMode::Image && output.output != m_imageOutput) {
        continue;
      }
      auto inst =
          std::make_unique<AnnotationSurface>(*m_wayland, m_renderContext, output, [this](AnnotationSurface& surface) {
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

  void AnnotationOverlay::destroySurfaces() {
    clearTextInput();
    // A gesture cut short by the teardown (Freeze mid-drag, an output going away) has a
    // snapshot pushed and a half-drawn annotation appended; roll it back rather than leave the
    // document with an interaction nobody can close.
    if (m_gestureActive && m_gestureInstance != nullptr) {
      documentFor(*m_gestureInstance).discardInteraction();
    }
    if (!m_instances.empty()) {
      // A tooltip is an xdg_popup on one of these layer surfaces and must not outlive it.
      TooltipManager::instance().forceDestroy();
    }
    m_instances.clear();
    m_gestureInstance = nullptr;
    m_gestureActive = false;
    m_panInstance = nullptr;
    m_textInstance = nullptr;
    m_textIndex.reset();
    m_moveIndex.reset();
    m_toolbarDragInstance = nullptr;
    m_cropDragging = false;
    clearBlurCache();
  }

  const ScreenshotImage* AnnotationOverlay::screenshot(const AnnotationSurface& instance) const {
    switch (m_mode) {
    case AnnotationMode::Live:
      return nullptr;
    case AnnotationMode::Image:
      return m_image.image.width > 0 ? &m_image : nullptr;
    case AnnotationMode::Frozen:
      break;
    }
    for (const auto& frozen : m_frozen) {
      if (frozen.output == instance.output()) {
        return &frozen.image;
      }
    }
    return nullptr;
  }

  const ScreencopyImage* AnnotationOverlay::background(const AnnotationSurface& instance) const {
    const ScreenshotImage* image = screenshot(instance);
    if (image == nullptr) {
      return nullptr;
    }
    const ScreencopyImage& chosen = image->imageForCursor(m_cursorVisible);
    return chosen.rgba.empty() ? nullptr : &chosen;
  }

  const char* AnnotationOverlay::cursorTooltipKey(const AnnotationSurface& instance) const {
    if (m_mode == AnnotationMode::Live) {
      return "bar.annotate.cursor-live";
    }
    const ScreenshotImage* image = screenshot(instance);
    if (image == nullptr) {
      return "bar.annotate.cursor-not-captured";
    }
    if (image->canToggleCursor()) {
      return "bar.annotate.cursor";
    }
    switch (image->cursorStatus) {
    case CursorToggleStatus::CaptureFailed:
      return "bar.annotate.cursor-capture-failed";
    case CursorToggleStatus::Available:
    case CursorToggleStatus::NotCaptured:
      return "bar.annotate.cursor-not-captured";
    }
    return "bar.annotate.cursor-not-captured";
  }

  std::uint64_t AnnotationOverlay::contentRevision() const noexcept {
    std::uint64_t generations = 0;
    for (const auto& [output, document] : m_documents) {
      generations += document.generation();
    }
    return (m_viewRevision << 32U) + generations;
  }

  AnnotationDocument& AnnotationOverlay::documentFor(const AnnotationSurface& instance) {
    return m_documents.try_emplace(instance.output()).first->second;
  }

  AnnotationSurface* AnnotationOverlay::instanceForSurface(const void* surface) {
    for (auto& inst : m_instances) {
      if (inst != nullptr && inst->layer().wlSurface() == surface) {
        return inst.get();
      }
    }
    return nullptr;
  }

  AnnotationSurface* AnnotationOverlay::exportTarget() {
    for (auto& inst : m_instances) {
      if (inst != nullptr && inst->pointerInside) {
        return inst.get();
      }
    }
    return m_instances.empty() ? nullptr : m_instances.front().get();
  }

  // Ink lives in GL textures the prepare-frame callback fills, and that callback only runs for
  // an update request; a plain redraw would present the previous frame's textures unchanged.
  void AnnotationOverlay::requestRedrawAll() {
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->layer().requestUpdateOnly();
      }
    }
  }

  void AnnotationOverlay::requestFullRefresh() {
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        inst->layer().requestLayout();
        inst->layer().requestUpdateOnly();
      }
    }
  }

  void AnnotationOverlay::abortWithError(const std::string& message) {
    if (!m_active) {
      return;
    }
    m_active = false;
    kLog.warn("aborting annotation overlay: {}", message);
    FailureCallback onFailure = m_onFailure;
    DeferredCall::callLater([this, onFailure, message] {
      m_active = true; // cancel() only fires the closed callback for an active overlay
      cancel();
      if (onFailure) {
        onFailure(message);
      }
    });
  }

  void AnnotationOverlay::applyCanvasView(AnnotationSurface& inst) {
    inst.applyView(documentFor(inst).crop());
    if (m_textInstance == &inst) {
      syncTextInputState();
    }
  }

  void AnnotationOverlay::zoomViewTo(AnnotationSurface& inst, double anchorX, double anchorY, double factor) {
    inst.zoomAt(anchorX, anchorY, factor);
    applyCanvasView(inst);
  }

  void AnnotationOverlay::zoomViewByButton(AnnotationSurface& inst, double factor) {
    inst.zoomByStep(factor);
    applyCanvasView(inst);
  }

  void AnnotationOverlay::resetView(AnnotationSurface& inst) {
    inst.setView(ViewTransform{}, true);
    applyCanvasView(inst);
  }

  void AnnotationOverlay::buildScene(AnnotationSurface& inst) {
    Renderer& renderer = inst.layer().renderTarget().renderer();
    UiPhaseScope layoutPhase(UiPhase::Layout);

    Node& root = inst.beginScene(renderer);
    auto* instPtr = &inst;

    // The toolbar is measured first because the Image-mode canvas centers below it.
    auto toolbar = inst.toolbar.build(toolbarActions(inst), toolbarState(inst));
    positionToolbar(inst);
    toolbar->layout(renderer);
    auto backdropPanel =
        inst.backdropPanel.build(m_backdrop, [this](const AnnotationBackdropPanel::Edit& edit) { editBackdrop(edit); });
    inst.backdropPanel.refresh(m_backdrop, backdropPanelOpen(), nullptr);
    backdropPanel->layout(renderer);
    auto strokePanel = inst.strokePanel.build({
        .setColor = [this](AnnotationColor color) { setToolColor(color); },
        .applySizePreset = [this](std::size_t index) { applySizePreset(index); },
        .adjustWidth = [this](double delta) { adjustToolWidth(delta); },
    });
    inst.strokePanel.refresh(m_tools, m_openPanel == AnnotationPanel::Stroke, nullptr);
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
    positionToolbar(inst);
    inst.layoutCanvas(m_mode == AnnotationMode::Image ? &m_image.image : nullptr, m_backdropLayoutPadding);

    if (!inst.allocateLayers(renderer)) {
      inst.dropScene();
      abortWithError(i18n::tr("bar.screenshot.overlay-alloc-failed"));
      return;
    }

    auto canvas = inst.buildCanvas(renderer, background(inst), m_mode == AnnotationMode::Image);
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

    inst.input().setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      if (m_wayland != nullptr) {
        m_wayland->setCursorShape(serial, shape);
      }
    });
    // Toolbar tooltips are xdg_popups parented to this layer surface, and they must die
    // before it does; destroySurfaces() force-destroys them.
    inst.input().setHoverChangeCallback([this, instPtr](InputArea* /*old*/, InputArea* next) {
      if (const Flex* bar = instPtr->toolbar.root(); next != nullptr && bar != nullptr) {
        // Open toward the roomier half of the output so the popup stays clear of the movable toolbar.
        const float toolbarCenterY = bar->y() + (bar->height() * 0.5F);
        const float surfaceCenterY = static_cast<float>(instPtr->layer().height()) * 0.5F;
        next->setTooltipPlacement(toolbarCenterY <= surfaceCenterY ? TooltipPlacement::Below : TooltipPlacement::Above);
      }
      TooltipManager::instance().onHoverChange(
          m_toolbarDragInstance != nullptr ? nullptr : next, instPtr->layer().layerSurface(), instPtr->output()
      );
    });
    inst.finishScene(documentFor(inst).crop());
    if (m_textInstance == &inst) {
      syncTextInputState();
    }
    if (m_gestureActive && m_gestureInstance == &inst) {
      redrawActive(inst);
    }
  }

  void AnnotationOverlay::prepareFrame(AnnotationSurface& inst) {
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

    const float scale = inst.layer().effectiveBufferScale();
    const Node* root = inst.sceneRoot();
    const bool needsBuild = root == nullptr
        || static_cast<std::uint32_t>(std::round(root->width())) != width
        || static_cast<std::uint32_t>(std::round(root->height())) != height
        || std::abs(inst.bufferScale() - scale) > 0.001F;
    if (needsBuild) {
      buildScene(inst);
      if (inst.sceneRoot() == nullptr) {
        return;
      }
    }

    AnnotationDocument& doc = documentFor(inst);
    // Toggling the cursor swaps the whole backdrop, and Blur samples it, so both re-upload.
    inst.swapBackground(renderer, background(inst));

    const bool gestureHere = m_gestureActive && m_gestureInstance == &inst;
    if (inst.committedStale(doc.generation(), gestureHere)) {
      inst.redrawCommitted(doc, m_gestureInstance == &inst ? m_moveIndex : std::nullopt);
    }
    if (inst.activeRedrawPending()) {
      redrawActive(inst, inst.pendingActiveBounds());
    }
    inst.uploadDirty(renderer);
    if (m_mode == AnnotationMode::Image) {
      inst.updateBackdropPreview(renderer, resolveScreenshotBackdrop(m_backdrop));
    }
    refreshToolbar(inst, &renderer);
  }

  AnnotationToolbar::Actions AnnotationOverlay::toolbarActions(AnnotationSurface& inst) {
    auto* instPtr = &inst;
    return {
        .dragHandle =
            [this, instPtr](bool pressed) {
              if (pressed) {
                beginToolbarDrag(*instPtr);
              } else if (m_toolbarDragInstance == instPtr) {
                m_toolbarDragInstance = nullptr;
              }
            },
        .dragHandleCancelled =
            [this, instPtr] {
              if (m_toolbarDragInstance == instPtr) {
                m_toolbarDragInstance = nullptr;
              }
            },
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

  AnnotationToolbar::State AnnotationOverlay::toolbarState(const AnnotationSurface& inst) {
    const AnnotationDocument& doc = documentFor(inst);
    return {
        .mode = m_mode,
        .tools = m_tools,
        .openPanel = m_openPanel,
        .screenshot = screenshot(inst),
        .cursorVisible = m_cursorVisible,
        .cursorTooltipKey = cursorTooltipKey(inst),
        .canUndo = doc.canUndo(),
        .canRedo = doc.canRedo(),
    };
  }

  void AnnotationOverlay::refreshToolbar(AnnotationSurface& inst, Renderer* renderer) {
    if (inst.toolbar.root() == nullptr) {
      return;
    }
    inst.toolbar.refresh(toolbarState(inst), renderer);
    inst.backdropPanel.refresh(m_backdrop, backdropPanelOpen(), renderer);
    inst.strokePanel.refresh(m_tools, m_openPanel == AnnotationPanel::Stroke, renderer);
    inst.zoomPanel.refresh(inst.view().zoom, m_openPanel == AnnotationPanel::Zoom, renderer);
    inst.capturePanel.refresh(m_openPanel == AnnotationPanel::Capture, renderer);
    positionToolbar(inst);
  }

  void AnnotationOverlay::applySizePreset(std::size_t index) {
    if (index >= kAnnotationSizePresets.size()) {
      return;
    }
    const AnnotationTool tool = m_tools.tool;
    m_tools.width[annotationToolIndex(tool)] =
        clampAnnotationToolWidth(tool, annotationToolDefaultWidth(tool) * kAnnotationSizePresets[index]);
    restyleActiveText();
    requestRedrawAll();
  }

  // Default placement is centered under the top edge. Each output keeps its own dragged spot,
  // clamped so it stays reachable when that output resizes.
  void AnnotationOverlay::positionToolbar(AnnotationSurface& inst) {
    if (inst.toolbar.root() == nullptr) {
      return;
    }
    const WaylandOutput* output = m_wayland != nullptr ? m_wayland->findOutputByWl(inst.output()) : nullptr;
    auto positionIt = m_toolbarPositions.find(inst.output());
    if (positionIt == m_toolbarPositions.end() && output != nullptr && !output->connectorName.empty()) {
      const auto savedIt = m_tools.toolbarPositions.find(output->connectorName);
      if (savedIt != m_tools.toolbarPositions.end()) {
        positionIt = m_toolbarPositions.emplace(inst.output(), savedIt->second).first;
      }
    }
    const bool remembered = positionIt != m_toolbarPositions.end();
    const auto placed = inst.placeToolbar(remembered ? std::optional(positionIt->second) : std::nullopt);
    if (!placed.has_value() || !remembered) {
      return;
    }
    positionIt->second = *placed;
    if (output != nullptr && !output->connectorName.empty()) {
      m_tools.toolbarPositions.insert_or_assign(output->connectorName, positionIt->second);
    }
  }

  void AnnotationOverlay::syncToolbarPositionsForConnectedOutputs() {
    if (m_wayland == nullptr) {
      return;
    }
    for (const auto& [outputHandle, position] : m_toolbarPositions) {
      const WaylandOutput* output = m_wayland->findOutputByWl(outputHandle);
      if (output != nullptr && !output->connectorName.empty()) {
        m_tools.toolbarPositions.insert_or_assign(output->connectorName, position);
      }
    }
  }

  // The grab is anchored in surface coordinates rather than as a delta inside the handle,
  // because a toolbar relayout moves the handle out from under the pointer mid-drag.
  void AnnotationOverlay::beginToolbarDrag(AnnotationSurface& inst) {
    const Flex* toolbar = inst.toolbar.root();
    if (toolbar == nullptr) {
      return;
    }
    m_toolbarDragInstance = &inst;
    TooltipManager::instance().forceDestroy();
    m_toolbarGrabX = static_cast<float>(m_pointerX) - toolbar->x();
    m_toolbarGrabY = static_cast<float>(m_pointerY) - toolbar->y();
  }

  void AnnotationOverlay::dragToolbarTo(double surfaceX, double surfaceY) {
    if (m_toolbarDragInstance == nullptr) {
      return;
    }
    AnnotationSurface& inst = *m_toolbarDragInstance;
    m_toolbarPositions.insert_or_assign(
        inst.output(),
        AnnotationPoint{
            .x = surfaceX - static_cast<double>(m_toolbarGrabX),
            .y = surfaceY - static_cast<double>(m_toolbarGrabY),
        }
    );
    positionToolbar(inst);
    inst.layer().requestRedraw();
  }

  // The active layer shows the gesture's annotation, with the text preedit and caret while editing.
  void AnnotationOverlay::redrawActive(AnnotationSurface& inst, std::optional<AnnotationRect> changedBounds) {
    const Annotation* target = nullptr;
    std::optional<Annotation> preview;
    std::optional<AnnotationRect> caret;
    if (m_gestureActive && m_gestureInstance == &inst) {
      AnnotationDocument& doc = documentFor(inst);
      if (m_moveIndex.has_value() && *m_moveIndex < doc.annotations().size()) {
        target = &doc.annotations()[*m_moveIndex];
      } else {
        target = doc.active();
      }
      const bool editingText = m_textIndex.has_value() && m_textInstance == &inst;
      if (target != nullptr && editingText) {
        if (!m_textPreedit.empty()) {
          preview = textEditPreview(*target);
          target = &*preview;
        }
        if (m_textPreedit.empty() || m_textPreeditCursor >= 0) {
          caret = textEditCaret(*target);
        }
      }
    }
    inst.paintActive(target, caret, changedBounds);
  }

  void AnnotationOverlay::updateCropVisuals(AnnotationSurface& inst) {
    inst.updateCropVisuals(documentFor(inst).crop());
  }

  bool AnnotationOverlay::onPointerEvent(const PointerEvent& event) {
    if (!m_active) {
      return false;
    }

    AnnotationSurface* target = instanceForSurface(event.surface);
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

    // Surface-local pointer position, kept for the toolbar drag which needs an absolute
    // anchor rather than the handle-relative deltas a relayout invalidates.
    if (event.type != PointerEvent::Type::Leave) {
      m_pointerX = event.sx;
      m_pointerY = event.sy;
    }

    switch (event.type) {
    case PointerEvent::Type::Enter:
      if (onTarget) {
        target->pointerInside = true;
        target->input().pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
      }
      return onTarget;
    case PointerEvent::Type::Leave:
      if (onTarget || target->pointerInside) {
        target->pointerInside = false;
        target->input().pointerLeave();
        return true;
      }
      return false;
    case PointerEvent::Type::Motion:
      if (onTarget) {
        target->pointerInside = true;
      }
      if (onTarget || target->pointerInside) {
        if (m_toolbarDragInstance != nullptr) {
          dragToolbarTo(event.sx, event.sy);
          return true;
        }
        target->input().pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
        return true;
      }
      return false;
    case PointerEvent::Type::Button: {
      if (onTarget) {
        target->pointerInside = true;
      }
      if (!onTarget && !target->pointerInside) {
        return false;
      }
      return target->input().pointerButton(
          static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, event.pressed, event.serial,
          event.time, event.touch
      );
    }
    case PointerEvent::Type::Axis:
      if (onTarget || target->pointerInside) {
        return target->input().pointerAxis(
            static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
            event.axisDiscrete, event.axisValue120, event.axisLines
        );
      }
      return false;
    }

    return false;
  }

  void AnnotationOverlay::onCanvasPress(AnnotationSurface& inst, double localX, double localY, bool pressed) {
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
      m_panAnchorX = localX;
      m_panAnchorY = localY;
      m_panStartX = inst.view().panX;
      m_panStartY = inst.view().panY;
      return;
    }

    // Drawing dismisses the stroke, zoom, and capture popovers; the press still starts the mark.
    if (closePopovers()) {
      requestRedrawAll();
    }

    // A fresh press elsewhere ends an open text edit before starting anything new.
    if (m_textIndex.has_value()) {
      commitTextEdit();
    }

    const AnnotationPoint point = inst.toCanvas(localX, localY);
    if (point.x < 0.0 || point.y < 0.0 || point.x > inst.canvasRect().width || point.y > inst.canvasRect().height) {
      return;
    }

    AnnotationDocument& doc = documentFor(inst);
    const AnnotationTool tool = m_tools.tool;
    const std::size_t index = annotationToolIndex(tool);
    const double width = m_tools.width[index];
    const AnnotationColor color = m_tools.color[index];

    m_gestureInstance = &inst;
    m_gestureStart = point;
    m_gestureLast = point;
    m_moved = false;
    m_moveIndex.reset();
    m_cropDragging = false;

    switch (tool) {
    case AnnotationTool::Move: {
      // Screen-space hit tolerance stays constant regardless of zoom.
      const auto hit = doc.hitTest(point, kMoveHitTolerance / inst.view().zoom);
      if (!hit.has_value()) {
        m_gestureInstance = nullptr;
        return;
      }
      doc.beginInteraction();
      m_moveIndex = hit;
      m_gestureActive = true;
      inst.invalidateCommitted();
      redrawActive(inst);
      break;
    }
    case AnnotationTool::Eraser:
      doc.beginInteraction();
      m_gestureActive = true;
      if (doc.eraseAlong(point, point, width / 2.0) > 0) {
        inst.invalidateCommitted();
      }
      break;
    case AnnotationTool::Crop:
      m_gestureActive = true;
      m_cropDragging = true;
      m_cropStart = point;
      doc.setCrop(std::nullopt);
      inst.markCommittedCurrent(doc.generation());
      updateCropVisuals(inst);
      break;
    case AnnotationTool::Text: {
      doc.beginInteraction();
      m_gestureActive = true;
      doc.push(
          Annotation{
              .tool = AnnotationTool::Text,
              .width = width,
              .stroke = color,
              .fill = AnnotationColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F},
              .points = {point},
              .text = {},
          }
      );
      m_textInstance = &inst;
      m_textIndex = doc.annotations().size() - 1;
      if (auto* service = m_wayland->textInputService(); service != nullptr) {
        service->setFocusedClient(inst.layer().wlSurface(), this);
      }
      redrawActive(inst);
      break;
    }
    case AnnotationTool::Numbering: {
      doc.beginInteraction();
      int count = 0;
      for (const auto& annotation : doc.annotations()) {
        if (annotation.tool == AnnotationTool::Numbering) {
          ++count;
        }
      }
      const Annotation& added = doc.push(
          Annotation{
              .tool = AnnotationTool::Numbering,
              .width = width,
              .stroke = color,
              .fill = AnnotationColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F},
              .points = {point},
              .text = std::to_string(count + 1),
          }
      );
      inst.foldIntoCommitted(added);
      doc.endInteraction();
      inst.markCommittedCurrent(doc.generation());
      m_gestureActive = false;
      m_gestureInstance = nullptr;
      break;
    }
    default: {
      doc.beginInteraction();
      m_gestureActive = true;
      AnnotationColor fill{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 0.0F};
      const bool shape = tool == AnnotationTool::Rectangle || tool == AnnotationTool::Circle;
      if (shape && m_tools.fill != AnnotationFillMode::Off) {
        fill = color;
        if (m_tools.fill == AnnotationFillMode::Semi) {
          fill.a = kSemiFillAlpha;
        }
      }
      std::vector<AnnotationPoint> points{point};
      if (annotationToolIsShape(tool)) {
        points.push_back(point);
      }
      doc.push(
          Annotation{
              .tool = tool,
              .width = width,
              .stroke = color,
              .fill = fill,
              .points = std::move(points),
              .text = {},
          }
      );
      redrawActive(inst);
      break;
    }
    }

    inst.layer().requestUpdateOnly();
  }

  void AnnotationOverlay::onCanvasMotion(AnnotationSurface& inst, double localX, double localY) {
    if (m_panInstance == &inst) {
      inst.setView(
          ViewTransform{
              .zoom = inst.view().zoom,
              .panX = m_panStartX + (localX - m_panAnchorX),
              .panY = m_panStartY + (localY - m_panAnchorY),
          },
          true
      );
      applyCanvasView(inst);
      return;
    }
    if (!m_gestureActive || m_gestureInstance != &inst) {
      return;
    }
    AnnotationDocument& doc = documentFor(inst);
    const AnnotationPoint point = inst.toCanvas(localX, localY);

    if (m_moveIndex.has_value()) {
      doc.offset(*m_moveIndex, point.x - m_gestureLast.x, point.y - m_gestureLast.y);
      m_gestureLast = point;
      m_moved = true;
      inst.invalidateCommitted();
      inst.queueActiveRedraw(std::nullopt);
    } else if (m_tools.tool == AnnotationTool::Eraser) {
      if (doc.eraseAlong(m_gestureLast, point, m_tools.width[annotationToolIndex(AnnotationTool::Eraser)] / 2.0) > 0) {
        inst.invalidateCommitted();
      }
      m_gestureLast = point;
    } else if (m_cropDragging) {
      doc.setCrop(
          AnnotationRect{
              .x = std::min(m_cropStart.x, point.x),
              .y = std::min(m_cropStart.y, point.y),
              .width = std::abs(point.x - m_cropStart.x),
              .height = std::abs(point.y - m_cropStart.y),
          }
      );
      inst.markCommittedCurrent(doc.generation());
      m_gestureLast = point;
      updateCropVisuals(inst);
    } else {
      Annotation* active = doc.active();
      if (active == nullptr) {
        return;
      }
      std::optional<AnnotationRect> changedBounds;
      if (annotationToolIsShape(active->tool)) {
        AnnotationPoint end = point;
        // A held Shift never produces a key event, so the constraint reads the seat's live state.
        const std::uint32_t modifiers = m_wayland != nullptr ? m_wayland->keyboardModifiers() : 0;
        if ((modifiers & KeyMod::Shift) != 0 && !active->points.empty()) {
          const AnnotationPoint start = active->points.front();
          end = (active->tool == AnnotationTool::Line || active->tool == AnnotationTool::Arrow)
              ? snapAngle45(start, point)
              : snapSquare(start, point);
        }
        if (active->points.size() < 2) {
          active->points.push_back(end);
        } else {
          active->points.back() = end;
        }
      } else if (active->points.empty()) {
        active->points.push_back(point);
      } else {
        const AnnotationPoint last = active->points.back();
        if (std::hypot(point.x - last.x, point.y - last.y) < kFreehandMinDistance) {
          return;
        }
        active->points.push_back(point);
        changedBounds = freehandTailBounds(active->points, active->width);
      }
      doc.touch();
      m_gestureLast = point;
      inst.queueActiveRedraw(changedBounds);
    }

    inst.layer().requestUpdateOnly();
  }

  void AnnotationOverlay::finishGesture() {
    if (!m_gestureActive || m_gestureInstance == nullptr) {
      return;
    }
    AnnotationSurface& inst = *m_gestureInstance;
    AnnotationDocument& doc = documentFor(inst);

    if (m_textIndex.has_value()) {
      // Releasing the button keeps the caret; Return or Escape ends the edit.
      return;
    }

    if (m_moveIndex.has_value()) {
      if (m_moved) {
        doc.endInteraction();
      } else {
        doc.discardInteraction();
      }
      m_moveIndex.reset();
      m_gestureActive = false;
      m_gestureInstance = nullptr;
      inst.invalidateCommitted();
      redrawActive(inst);
    } else if (m_cropDragging) {
      m_cropDragging = false;
      m_gestureActive = false;
      m_gestureInstance = nullptr;
      if (const auto crop = doc.crop(); crop.has_value() && (crop->width < 2.0 || crop->height < 2.0)) {
        doc.setCrop(std::nullopt);
      }
      inst.markCommittedCurrent(doc.generation());
      updateCropVisuals(inst);
    } else if (m_tools.tool == AnnotationTool::Eraser) {
      doc.endInteraction();
      m_gestureActive = false;
      m_gestureInstance = nullptr;
    } else {
      if (Annotation* active = doc.active(); active != nullptr) {
        if (annotationToolIsFreehand(active->tool)
            && simplifyFreehandPoints(active->points, kFreehandSimplifyTolerance)) {
          doc.touch();
        }
        inst.foldIntoCommitted(*active);
      }
      doc.endInteraction();
      m_gestureActive = false;
      m_gestureInstance = nullptr;
      inst.markCommittedCurrent(doc.generation());
      redrawActive(inst);
    }

    inst.layer().requestUpdateOnly();
  }

  void AnnotationOverlay::commitTextEdit() {
    if (!m_textIndex.has_value() || m_textInstance == nullptr) {
      return;
    }
    AnnotationSurface& inst = *m_textInstance;
    AnnotationDocument& doc = documentFor(inst);
    Annotation* target = doc.active();
    const bool discard = target == nullptr || target->text.empty();

    clearTextInput();
    m_textIndex.reset();
    m_textInstance = nullptr;
    if (discard) {
      doc.discardInteraction();
    } else {
      inst.foldIntoCommitted(*target);
      doc.endInteraction();
    }
    m_gestureActive = false;
    m_gestureInstance = nullptr;
    inst.markCommittedCurrent(doc.generation());
    redrawActive(inst);
    inst.layer().requestUpdateOnly();
  }

  void AnnotationOverlay::cancelTextEdit() {
    if (!m_textIndex.has_value() || m_textInstance == nullptr) {
      return;
    }
    AnnotationSurface& inst = *m_textInstance;
    AnnotationDocument& doc = documentFor(inst);
    clearTextInput();
    m_textIndex.reset();
    m_textInstance = nullptr;
    doc.discardInteraction();
    m_gestureActive = false;
    m_gestureInstance = nullptr;
    inst.markCommittedCurrent(doc.generation());
    redrawActive(inst);
    inst.layer().requestUpdateOnly();
  }

  void AnnotationOverlay::clearTextInput() {
    m_textPreedit.clear();
    if (m_textInputService != nullptr) {
      m_textInputService->clearFocusedClient(this);
    }
  }

  void AnnotationOverlay::syncTextInputState() {
    if (m_textInputService != nullptr) {
      m_textInputService->notifyClientStateChanged(this, TextInputChangeCause::Other);
    }
  }

  Annotation AnnotationOverlay::textEditPreview(const Annotation& target) const {
    Annotation preview = target;
    preview.text += m_textPreedit;
    return preview;
  }

  AnnotationRect AnnotationOverlay::textEditCaret(const Annotation& preview) const {
    if (m_textPreedit.empty() || m_textPreeditCursor < 0) {
      return measureTextCaret(preview, kCaretWidth);
    }
    const std::size_t offset = std::min(static_cast<std::size_t>(m_textPreeditCursor), m_textPreedit.size());
    return measureTextCaret(preview, kCaretWidth, preview.text.size() - m_textPreedit.size() + offset);
  }

  TextInputState AnnotationOverlay::textInputState() const {
    if (m_textInstance == nullptr || !m_textIndex.has_value()) {
      return {};
    }
    const AnnotationSurface& inst = *m_textInstance;
    const Annotation& target = m_documents.at(inst.output()).annotations()[*m_textIndex];
    const AnnotationRect caret = textEditCaret(textEditPreview(target));
    const AnnotationPoint position = inst.toSurface({.x = caret.x, .y = caret.y});
    const auto cursor = static_cast<std::int32_t>(target.text.size());
    return {
        .surroundingText = target.text,
        .cursor = cursor,
        .anchor = cursor,
        .cursorRectX = static_cast<std::int32_t>(std::floor(position.x)),
        .cursorRectY = static_cast<std::int32_t>(std::floor(position.y)),
        .cursorRectWidth = static_cast<std::int32_t>(std::ceil(caret.width * inst.view().zoom)),
        .cursorRectHeight = static_cast<std::int32_t>(std::ceil(caret.height * inst.view().zoom)),
    };
  }

  void AnnotationOverlay::textInputApplyEdit(const TextInputEdit& edit) {
    if (m_textInstance == nullptr || !m_textIndex.has_value()) {
      return;
    }
    Annotation* target = documentFor(*m_textInstance).active();
    if (target == nullptr) {
      return;
    }

    bool committedChanged = false;
    if (edit.hasDelete && edit.deleteBeforeLength != 0 && !target->text.empty()) {
      const std::size_t bytes = std::min<std::size_t>(edit.deleteBeforeLength, target->text.size());
      const std::size_t end = target->text.size() - bytes;
      while (target->text.size() > end) {
        popUtf8(target->text);
      }
      committedChanged = true;
    }
    if (edit.hasCommitText && !edit.commitText.empty()) {
      target->text += edit.commitText;
      committedChanged = true;
    }
    const std::string_view preedit = edit.hasPreedit ? std::string_view(edit.preeditText) : std::string_view{};
    const std::int32_t preeditCursor =
        preedit.empty() ? 0 : (edit.preeditCursorEnd >= 0 ? edit.preeditCursorEnd : edit.preeditCursorBegin);
    if (committedChanged || m_textPreedit != preedit || m_textPreeditCursor != preeditCursor) {
      m_textPreedit = preedit;
      m_textPreeditCursor = preeditCursor;
      refreshTextEdit(committedChanged);
    }
    if (edit.submit && m_textPreedit.empty()) {
      commitTextEdit();
    }
  }

  void AnnotationOverlay::textInputResetPreedit() {
    if (!m_textPreedit.empty()) {
      m_textPreedit.clear();
      refreshTextEdit(false);
    }
  }

  void AnnotationOverlay::textInputActivated(TextInputService& service) { m_textInputService = &service; }

  void AnnotationOverlay::textInputDeactivated(TextInputService& service) {
    if (m_textInputService == &service) {
      m_textInputService = nullptr;
    }
  }

  void AnnotationOverlay::refreshTextEdit(bool committedChanged) {
    AnnotationSurface& inst = *m_textInstance;
    if (committedChanged) {
      AnnotationDocument& doc = documentFor(inst);
      doc.touch();
      inst.markCommittedCurrent(doc.generation());
    }
    inst.queueActiveRedraw(std::nullopt);
    inst.layer().requestUpdateOnly();
  }

  bool AnnotationOverlay::handleTextKey(const KeyboardEvent& event) {
    if (!m_textIndex.has_value() || m_textInstance == nullptr) {
      return false;
    }
    // An IME composition owns editing keys until it commits or clears its preedit.
    if (!m_textPreedit.empty() || event.preedit) {
      return true;
    }
    if (KeySymbol::isEnter(event.sym)) {
      commitTextEdit();
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      cancelTextEdit();
      return true;
    }

    Annotation* target = documentFor(*m_textInstance).active();
    if (target == nullptr) {
      cancelTextEdit();
      return true;
    }

    if (KeySymbol::isBackspace(event.sym)) {
      popUtf8(target->text);
    } else if (isPlainPrintableKey(event.utf32, event.modifiers, event.preedit)) {
      appendUtf8(target->text, event.utf32);
    } else {
      // Every other key is swallowed so shortcuts cannot fire mid-word.
      return true;
    }
    refreshTextEdit(true);
    syncTextInputState();
    return true;
  }

  bool AnnotationOverlay::handleToolKey(std::uint32_t sym) {
    const auto pick = [&](AnnotationTool tool) {
      selectTool(tool);
      return true;
    };
    switch (sym) {
    case XKB_KEY_m:
    case XKB_KEY_M:
      return pick(AnnotationTool::Move);
    case XKB_KEY_b:
    case XKB_KEY_B:
      return pick(AnnotationTool::Brush);
    case XKB_KEY_h:
    case XKB_KEY_H:
      return pick(AnnotationTool::Highlighter);
    case XKB_KEY_l:
    case XKB_KEY_L:
      return pick(AnnotationTool::Line);
    case XKB_KEY_a:
    case XKB_KEY_A:
      return pick(AnnotationTool::Arrow);
    case XKB_KEY_s:
    case XKB_KEY_S:
      return pick(AnnotationTool::Rectangle);
    case XKB_KEY_o:
    case XKB_KEY_O:
      return pick(AnnotationTool::Circle);
    case XKB_KEY_t:
    case XKB_KEY_T:
      return pick(AnnotationTool::Text);
    case XKB_KEY_n:
    case XKB_KEY_N:
      return pick(AnnotationTool::Numbering);
    case XKB_KEY_u:
    case XKB_KEY_U:
      return pick(AnnotationTool::Blur);
    case XKB_KEY_e:
    case XKB_KEY_E:
      return pick(AnnotationTool::Eraser);
    case XKB_KEY_c:
    case XKB_KEY_C:
      return pick(AnnotationTool::Crop);
    case XKB_KEY_f:
    case XKB_KEY_F:
      cycleFill();
      return true;
    case XKB_KEY_z:
    case XKB_KEY_Z:
      requestFreeze();
      return true;
    case XKB_KEY_p:
    case XKB_KEY_P:
      toggleCursor();
      return true;
    case XKB_KEY_1:
    case XKB_KEY_2:
    case XKB_KEY_3:
    case XKB_KEY_4:
    case XKB_KEY_5:
    case XKB_KEY_6:
    case XKB_KEY_7:
    case XKB_KEY_8:
      // Same as clicking swatch 1 to 8; tools that ignore color leave the key unhandled.
      if (!annotationToolUsesColor(m_tools.tool)) {
        return false;
      }
      setToolColor(kAnnotationSwatches[sym - XKB_KEY_1].color);
      return true;
    case XKB_KEY_bracketleft:
      adjustToolWidth(-1.0);
      return true;
    case XKB_KEY_bracketright:
      adjustToolWidth(1.0);
      return true;
    default:
      return false;
    }
  }

  bool AnnotationOverlay::onKeyboardEvent(const KeyboardEvent& event) {
    if (!m_active || m_wayland == nullptr) {
      return false;
    }
    // On niri an older exclusive panel such as the launcher keeps the keyboard under the editor;
    // the keys still belong to the editor, on the instance the export would use (#4641).
    AnnotationSurface* keyboardInst = instanceForSurface(m_wayland->lastKeyboardSurface());
    if (keyboardInst == nullptr) {
      keyboardInst = exportTarget();
    }
    if (keyboardInst == nullptr) {
      return false;
    }

    // A focused backdrop value box takes the keyboard; Escape hands focus back to the canvas, which
    // commits the box like clicking elsewhere.
    if (keyboardInst->backdropPanel.inputFocused(keyboardInst->input())) {
      AnnotationSurface& inst = *keyboardInst;
      if (event.pressed && KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
        inst.input().setFocus(inst.canvas());
      } else {
        inst.input().keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
      }
      if (inst.sceneRoot() != nullptr && (inst.sceneRoot()->paintDirty() || inst.sceneRoot()->layoutDirty())) {
        if (inst.sceneRoot()->layoutDirty()) {
          inst.layer().requestLayout();
        } else {
          inst.layer().requestRedraw();
        }
      }
      return true;
    }

    if (!event.pressed) {
      return false;
    }

    if (m_textIndex.has_value()) {
      return handleTextKey(event);
    }

    const bool ctrl = (event.modifiers & KeyMod::Ctrl) != 0;
    const bool shift = (event.modifiers & KeyMod::Shift) != 0;

    if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      if (closePopovers()) {
        requestRedrawAll();
        return true;
      }
      if (m_gestureActive && m_gestureInstance != nullptr) {
        AnnotationSurface* inst = m_gestureInstance;
        AnnotationDocument& doc = documentFor(*inst);
        m_gestureActive = false;
        m_gestureInstance = nullptr;
        m_moveIndex.reset();
        m_cropDragging = false;
        doc.discardInteraction();
        inst->invalidateCommitted();
        redrawActive(*inst);
        updateCropVisuals(*inst);
        inst->layer().requestUpdateOnly();
        return true;
      }
      if (AnnotationSurface* inst = exportTarget(); inst != nullptr && documentFor(*inst).crop().has_value()) {
        AnnotationDocument& doc = documentFor(*inst);
        doc.setCrop(std::nullopt);
        inst->markCommittedCurrent(doc.generation());
        updateCropVisuals(*inst);
        inst->layer().requestUpdateOnly();
        return true;
      }
      closeOverlay();
      return true;
    }

    if (ctrl) {
      if (event.sym == XKB_KEY_0 || event.sym == XKB_KEY_KP_0) {
        resetView(*keyboardInst);
        return true;
      }
      if (event.sym == XKB_KEY_minus || event.sym == XKB_KEY_KP_Subtract) {
        zoomViewByButton(*keyboardInst, 1.0 / kToolbarZoomStep);
        return true;
      }
      if (event.sym == XKB_KEY_plus || event.sym == XKB_KEY_equal || event.sym == XKB_KEY_KP_Add) {
        zoomViewByButton(*keyboardInst, kToolbarZoomStep);
        return true;
      }
      if (event.sym == XKB_KEY_r || event.sym == XKB_KEY_R) {
        requestCaptureRegion();
        return true;
      }
      if (event.sym == XKB_KEY_w || event.sym == XKB_KEY_W) {
        requestCaptureWindow();
        return true;
      }
    }
    if (ctrl && (event.sym == XKB_KEY_z || event.sym == XKB_KEY_Z)) {
      if (shift) {
        redo();
      } else {
        undo();
      }
      return true;
    }
    if (ctrl && (event.sym == XKB_KEY_y || event.sym == XKB_KEY_Y)) {
      redo();
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::Copy, event.sym, event.modifiers)) {
      requestExport(AnnotationExport::Copy);
      return true;
    }
    if (KeybindMatcher::matches(KeybindAction::Save, event.sym, event.modifiers)) {
      requestExport(AnnotationExport::Save);
      return true;
    }
    if (KeySymbol::isEnter(event.sym)) {
      if (m_mode == AnnotationMode::Image) {
        requestExport(AnnotationExport::Done);
        return true;
      }
      return false;
    }
    if (ctrl || (event.modifiers & (KeyMod::Alt | KeyMod::Super)) != 0) {
      return false;
    }
    return handleToolKey(event.sym);
  }

  // A toolbar click while the caret is live would otherwise be swallowed: the open text
  // interaction counts as a gesture, and gestures block tool switching.
  void AnnotationOverlay::commitPendingText() {
    if (m_textIndex.has_value()) {
      commitTextEdit();
    }
  }

  // Restyling mid-edit retargets the text under the caret, so S/M/L and the swatches read as
  // acting on what is on screen instead of only on the next annotation.
  void AnnotationOverlay::restyleActiveText() {
    if (!m_textIndex.has_value() || m_textInstance == nullptr) {
      return;
    }
    AnnotationSurface& inst = *m_textInstance;
    AnnotationDocument& doc = documentFor(inst);
    Annotation* target = doc.active();
    if (target == nullptr || target->tool != AnnotationTool::Text) {
      return;
    }
    const std::size_t index = annotationToolIndex(AnnotationTool::Text);
    target->width = m_tools.width[index];
    target->stroke = m_tools.color[index];
    refreshTextEdit(true);
    syncTextInputState();
  }

  void AnnotationOverlay::selectTool(AnnotationTool tool) {
    commitPendingText();
    if (m_gestureActive) {
      return;
    }
    if (!annotationToolAvailable(tool, m_mode)) {
      return;
    }
    m_tools.tool = tool;
    // The stroke button hides for tools without a stroke; its popover goes with it.
    if (!annotationToolUsesSize(tool) && m_openPanel == AnnotationPanel::Stroke) {
      m_openPanel = AnnotationPanel::None;
    }
    requestRedrawAll();
  }

  void AnnotationOverlay::setToolColor(AnnotationColor color) {
    m_tools.color[annotationToolIndex(m_tools.tool)] = color;
    restyleActiveText();
    requestRedrawAll();
  }

  void AnnotationOverlay::adjustToolWidth(double delta) {
    const std::size_t index = annotationToolIndex(m_tools.tool);
    m_tools.width[index] = clampAnnotationToolWidth(m_tools.tool, m_tools.width[index] + delta);
    restyleActiveText();
    requestRedrawAll();
  }

  void AnnotationOverlay::cycleFill(bool forward) {
    commitPendingText();
    m_tools.fill = nextAnnotationFillMode(m_tools.fill, forward);
    requestRedrawAll();
  }

  void AnnotationOverlay::undo() {
    commitPendingText();
    if (m_gestureActive) {
      return;
    }
    AnnotationSurface* inst = exportTarget();
    if (inst == nullptr || !documentFor(*inst).undo()) {
      return;
    }
    inst->invalidateCommitted();
    updateCropVisuals(*inst);
    inst->layer().requestUpdateOnly();
  }

  void AnnotationOverlay::redo() {
    commitPendingText();
    if (m_gestureActive) {
      return;
    }
    AnnotationSurface* inst = exportTarget();
    if (inst == nullptr || !documentFor(*inst).redo()) {
      return;
    }
    inst->invalidateCommitted();
    updateCropVisuals(*inst);
    inst->layer().requestUpdateOnly();
  }

  void AnnotationOverlay::requestFreeze() {
    commitPendingText();
    if (!m_active || m_mode != AnnotationMode::Live) {
      return;
    }
    if (!m_onFreeze) {
      return;
    }
    FreezeCallback onFreeze = m_onFreeze;
    DeferredCall::callLater([onFreeze] { onFreeze(); });
  }

  void AnnotationOverlay::requestCaptureRegion() {
    if (!m_active || !m_onCaptureRegion) {
      return;
    }
    CaptureRegionCallback onCaptureRegion = m_onCaptureRegion;
    DeferredCall::callLater([onCaptureRegion] { onCaptureRegion(); });
  }

  void AnnotationOverlay::requestCaptureWindow() {
    if (!m_active || !m_onCaptureWindow) {
      return;
    }
    // A failed window capture keeps the editor open, so do not leave the popover behind.
    if (m_openPanel == AnnotationPanel::Capture) {
      m_openPanel = AnnotationPanel::None;
      requestRedrawAll();
    }
    CaptureWindowCallback onCaptureWindow = m_onCaptureWindow;
    DeferredCall::callLater([onCaptureWindow] { onCaptureWindow(); });
  }

  void AnnotationOverlay::toggleCursor(AnnotationSurface* instance) {
    if (!m_active) {
      return;
    }
    if (instance == nullptr) {
      instance = exportTarget();
    }
    if (instance == nullptr) {
      return;
    }
    const ScreenshotImage* image = screenshot(*instance);
    if (image == nullptr || !image->canToggleCursor()) {
      if (m_onFeedback) {
        const std::string message = i18n::tr(cursorTooltipKey(*instance));
        FeedbackCallback onFeedback = m_onFeedback;
        DeferredCall::callLater([onFeedback, message] { onFeedback(message); });
      }
      return;
    }
    commitPendingText();
    m_cursorVisible = !m_cursorVisible;
    ++m_viewRevision;
    requestRedrawAll();
  }

  void AnnotationOverlay::requestExport(AnnotationExport action) {
    if (!m_active || m_mode == AnnotationMode::Live) {
      return;
    }
    if (m_textIndex.has_value()) {
      commitTextEdit();
    }
    AnnotationSurface* inst = exportTarget();
    if (inst == nullptr) {
      return;
    }
    const ScreencopyImage* bg = background(*inst);
    if (bg == nullptr) {
      if (m_onFailure) {
        m_onFailure(i18n::tr("bar.screenshot.annotate-export-failed"));
      }
      return;
    }

    ScreencopyImage image = composeExport(*bg, inst->canvasRect().width, inst->canvasRect().height, documentFor(*inst));
    if (image.rgba.empty()) {
      if (m_onFailure) {
        m_onFailure(i18n::tr("bar.screenshot.annotate-export-failed"));
      }
      return;
    }
    const bool accepted = !m_onExport || m_onExport(std::move(image), action);
    if (accepted && action == AnnotationExport::Done) {
      closeOverlay();
    }
  }

  void AnnotationOverlay::closeOverlay() {
    if (!m_active) {
      return;
    }
    DeferredCall::callLater([this] { cancel(); });
  }

  bool AnnotationOverlay::backdropPanelOpen() const {
    return m_openPanel == AnnotationPanel::Backdrop && m_mode == AnnotationMode::Image;
  }

  void AnnotationOverlay::togglePanel(AnnotationPanel panel) {
    m_openPanel = m_openPanel == panel ? AnnotationPanel::None : panel;
    requestRedrawAll();
  }

  // Drawing, Escape and closing dismiss the toolbar popovers; the backdrop panel stays open.
  bool AnnotationOverlay::closePopovers() {
    if (m_openPanel == AnnotationPanel::None || m_openPanel == AnnotationPanel::Backdrop) {
      return false;
    }
    m_openPanel = AnnotationPanel::None;
    return true;
  }

  void AnnotationOverlay::editBackdrop(const std::function<void(BackdropConfig&)>& edit) {
    edit(m_backdrop);
    m_backdropEdited = true;
    ++m_viewRevision;
    requestRedrawAll();
  }

  void AnnotationOverlay::persistToolState() {
    if (!m_stateSetter) {
      return;
    }
    m_stateSetter("tool", annotationToolName(m_tools.tool));
    m_stateSetter("fill", annotationFillModeName(m_tools.fill));
    syncToolbarPositionsForConnectedOutputs();
    nlohmann::json toolbarPositions = nlohmann::json::object();
    for (const auto& [outputName, position] : m_tools.toolbarPositions) {
      toolbarPositions[outputName] = {{"x", position.x}, {"y", position.y}};
    }
    m_stateSetter("toolbar_positions", toolbarPositions.dump());
    for (std::size_t i = 0; i < kAnnotationToolCount; ++i) {
      const std::string name(annotationToolName(static_cast<AnnotationTool>(i)));
      m_stateSetter(std::format("width_{}", name), std::format("{}", m_tools.width[i]));
      const AnnotationColor& color = m_tools.color[i];
      m_stateSetter(std::format("color_{}", name), std::format("{},{},{},{}", color.r, color.g, color.b, color.a));
    }
  }

} // namespace capture
