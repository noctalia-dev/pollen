#include "capture/screenshot_region_overlay.h"

#include "capture/screenshot_compose.h"
#include "capture/screenshot_geometry.h"
#include "capture/screenshot_region_badge.h"
#include "capture/screenshot_region_bars.h"
#include "capture/screenshot_region_frame.h"
#include "capture/screenshot_targets.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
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
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/image.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

namespace capture {
  namespace {

    constexpr Logger kLog("screenshot-region");

    LayerShellKeyboard overlayKeyboardMode() { return LayerShellKeyboard::Exclusive; }

    const ScreencopyImage* frozenImageForOutput(const std::vector<FrozenScreenshot>& screenshots, wl_output* output) {
      for (const auto& entry : screenshots) {
        if (entry.output == output) {
          return &entry.image.image;
        }
      }
      return nullptr;
    }

  } // namespace

  struct ScreenshotRegionOverlay::Instance {
    wl_output* output = nullptr;
    std::unique_ptr<LayerSurface> surface;
    std::unique_ptr<Node> sceneRoot;
    InputArea* input = nullptr;
    Image* backdrop = nullptr;
    RegionFrame frame;
    Flex* confirmHint = nullptr;
    Label* confirmHintLabel = nullptr;
    AnimationManager animations;
    InputDispatcher inputDispatcher;
    bool pointerInside = false;
  };

  ScreenshotRegionOverlay::ScreenshotRegionOverlay() = default;

  ScreenshotRegionOverlay::~ScreenshotRegionOverlay() = default;

  void ScreenshotRegionOverlay::initialize(WaylandConnection& wayland, RenderContext* renderContext) {
    m_wayland = &wayland;
    m_renderContext = renderContext;
  }

  void ScreenshotRegionOverlay::setCompleteCallback(CompleteCallback callback) { m_onComplete = std::move(callback); }

  void ScreenshotRegionOverlay::setFailureCallback(FailureCallback callback) { m_onFailure = std::move(callback); }

  void ScreenshotRegionOverlay::setConfirmKeybindLabels(
      std::string copyLabel, std::string saveLabel, std::string cancelLabel
  ) {
    m_copyKeybindLabel = std::move(copyLabel);
    m_saveKeybindLabel = std::move(saveLabel);
    m_cancelKeybindLabel = std::move(cancelLabel);
  }

  void ScreenshotRegionOverlay::setRegionModifier(std::uint32_t mask, bool spaceKey) {
    m_regionModifierMask = mask;
    m_regionModifierSpace = spaceKey;
  }

  void ScreenshotRegionOverlay::setSelectionBorderWidth(float width) { m_selectionBorderWidth = width; }

  void ScreenshotRegionOverlay::setDimOpacity(float opacity) { m_dimOpacity = opacity; }

  void ScreenshotRegionOverlay::setShowRegionHint(bool show) { m_showRegionHint = show; }

  void ScreenshotRegionOverlay::setShowRegionDimensions(bool show) { m_showRegionDimensions = show; }

  void ScreenshotRegionOverlay::applyCursorShape(std::uint32_t shape) {
    for (auto& instance : m_instances) {
      if (instance->input != nullptr) {
        instance->input->setCursorShape(shape);
      }
    }
    // Stored shapes only reach the compositor on pointer events, so push it explicitly.
    if (m_wayland != nullptr) {
      m_wayland->setCursorShape(0, shape);
    }
  }

  void ScreenshotRegionOverlay::onModifiersChanged() {
    if (!modifierMode() || m_dragging || !m_confirming) {
      return;
    }
    applyCursorShape(
        modifierHeld() ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALL_SCROLL : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR
    );
  }

  bool ScreenshotRegionOverlay::modifierMode() const { return m_regionModifierMask != 0 || m_regionModifierSpace; }

  bool ScreenshotRegionOverlay::modifierHeld() const {
    if (m_regionModifierSpace) {
      return m_spaceHeld;
    }
    return m_regionModifierMask != 0 && (m_wayland->keyboardModifiers() & m_regionModifierMask) != 0;
  }

  void ScreenshotRegionOverlay::setSpaceHeld(bool held) {
    if (m_spaceHeld == held) {
      return;
    }
    m_spaceHeld = held;
    if (!held && m_dragging && m_drag.mode != DragMode::NewSelection) {
      // Releasing Space ends the move/resize it started; the button release that follows is ignored.
      m_dragging = false;
      m_dragButton = 0;
      applyCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR);
      completeSelection();
      return;
    }
    onModifiersChanged();
  }

  void ScreenshotRegionOverlay::setFrozenScreenshots(std::vector<FrozenScreenshot> screenshots) {
    m_frozenScreenshots = std::move(screenshots);
  }

  std::vector<FrozenScreenshot> ScreenshotRegionOverlay::takeFrozenScreenshots() {
    std::vector<FrozenScreenshot> screenshots = std::move(m_frozenScreenshots);
    m_frozenScreenshots.clear();
    return screenshots;
  }

  void ScreenshotRegionOverlay::begin(
      bool freezeScreen, bool fullscreenPick, bool confirmRegion, std::optional<LogicalRect> initialRegion
  ) {
    if (m_wayland == nullptr || m_renderContext == nullptr) {
      return;
    }
    destroySurfaces();
    m_abandonedRegion.reset();
    m_freezeScreen = freezeScreen;
    m_fullscreenPick = fullscreenPick;
    m_confirmRegion = confirmRegion && !fullscreenPick;
    m_confirming = false;
    m_active = true;
    m_dragging = false;
    m_selectionPending = false;
    m_spaceHeld = false;
    if (!fullscreenPick && initialRegion.has_value() && initialRegion->width >= 2 && initialRegion->height >= 2) {
      m_drag.startX = static_cast<double>(initialRegion->x);
      m_drag.startY = static_cast<double>(initialRegion->y);
      m_drag.currentX = static_cast<double>(initialRegion->x + initialRegion->width);
      m_drag.currentY = static_cast<double>(initialRegion->y + initialRegion->height);
      m_confirming = true;
    }
    ensureSurfaces();
    if (m_confirming) {
      updateSelectionVisuals();
    }
    for (auto& inst : m_instances) {
      if (inst->surface != nullptr) {
        inst->surface->requestLayout();
        inst->surface->requestRedraw();
      }
    }
  }

  void ScreenshotRegionOverlay::cancel() {
    m_active = false;
    m_dragging = false;
    m_selectionPending = false;
    m_confirming = false;
    m_freezeScreen = false;
    m_fullscreenPick = false;
    m_confirmRegion = false;
    m_frozenScreenshots.clear();
    destroySurfaces();
  }

  void ScreenshotRegionOverlay::cancelSelection() {
    if (!m_active) {
      return;
    }
    DeferredCall::callLater([this] {
      if (!m_active) {
        return;
      }
      m_abandonedRegion = selectionRectIfValid();
      cancel();
      if (m_onComplete) {
        m_onComplete(std::nullopt, nullptr, ConfirmAction::None);
      }
    });
  }

  std::optional<LogicalRect> ScreenshotRegionOverlay::takeAbandonedRegion() {
    return std::exchange(m_abandonedRegion, std::nullopt);
  }

  std::optional<LogicalRect> ScreenshotRegionOverlay::selectionRectIfValid() const {
    if (m_fullscreenPick) {
      return std::nullopt;
    }
    const int globalX0 = static_cast<int>(std::floor(std::min(m_drag.startX, m_drag.currentX)));
    const int globalY0 = static_cast<int>(std::floor(std::min(m_drag.startY, m_drag.currentY)));
    const int globalX1 = static_cast<int>(std::ceil(std::max(m_drag.startX, m_drag.currentX)));
    const int globalY1 = static_cast<int>(std::ceil(std::max(m_drag.startY, m_drag.currentY)));
    const int width = globalX1 - globalX0;
    const int height = globalY1 - globalY0;
    if (width < 2 || height < 2) {
      return std::nullopt;
    }
    return LogicalRect{.x = globalX0, .y = globalY0, .width = width, .height = height};
  }

  void ScreenshotRegionOverlay::onOutputChange() {
    if (!m_active) {
      return;
    }
    if (!m_instances.empty() && !surfacesMatchOutputs()) {
      destroySurfaces();
      ensureSurfaces();
    }
  }

  bool ScreenshotRegionOverlay::surfacesMatchOutputs() const {
    if (m_wayland == nullptr) {
      return m_instances.empty();
    }
    const auto& outputs = m_wayland->outputs();
    if (m_instances.size() != outputs.size()) {
      return false;
    }
    for (std::size_t i = 0; i < outputs.size(); ++i) {
      if (m_instances[i] == nullptr || m_instances[i]->output != outputs[i].output) {
        return false;
      }
    }
    return true;
  }

  void ScreenshotRegionOverlay::ensureSurfaces() {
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

      auto inst = std::make_unique<Instance>();
      inst->output = output.output;

      auto config = LayerSurfaceConfig{
          .nameSpace = "pollen-screenshot-region",
          .layer = LayerShellLayer::Overlay,
          .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
          .width = 0,
          .height = 0,
          .exclusiveZone = -1,
          .keyboard = overlayKeyboardMode(),
          .defaultWidth = static_cast<std::uint32_t>(output.logicalWidth),
          .defaultHeight = static_cast<std::uint32_t>(output.logicalHeight),
      };

      inst->surface = std::make_unique<LayerSurface>(*m_wayland, std::move(config));
      auto* instPtr = inst.get();
      inst->surface->setRenderContext(m_renderContext);
      inst->surface->setAnimationManager(&inst->animations);
      inst->surface->setConfigureCallback([instPtr](std::uint32_t /*width*/, std::uint32_t /*height*/) {
        instPtr->surface->requestLayout();
      });
      inst->surface->setPrepareFrameCallback([this, instPtr](bool needsUpdate, bool needsLayout) {
        prepareFrame(*instPtr, needsUpdate, needsLayout);
      });

      if (!inst->surface->initialize(output.output)) {
        kLog.warn("failed to initialize screenshot region overlay on {}", output.connectorName);
        continue;
      }

      m_instances.push_back(std::move(inst));
    }
  }

  void ScreenshotRegionOverlay::destroySurfaces() {
    for (auto& inst : m_instances) {
      if (inst != nullptr) {
        if (inst->backdrop != nullptr && inst->surface != nullptr && m_renderContext != nullptr) {
          Renderer& renderer = inst->surface->renderTarget().renderer();
          inst->backdrop->clear(renderer);
        }
        inst->inputDispatcher.setSceneRoot(nullptr);
        inst->animations.cancelAll();
      }
    }
    m_instances.clear();
    m_dragging = false;
  }

  void ScreenshotRegionOverlay::prepareFrame(Instance& inst, bool /*needsUpdate*/, bool /*needsLayout*/) {
    if (!m_active || m_renderContext == nullptr || inst.surface == nullptr) {
      return;
    }

    const auto width = inst.surface->width();
    const auto height = inst.surface->height();
    if (width == 0 || height == 0) {
      return;
    }

    // The overlay's EGL surface could not be made current (e.g. EGL_BAD_ALLOC when the
    // driver is out of video memory). Painting would be a no-op, leaving an invisible
    // fullscreen surface that eats input, so tear down and report instead of spinning.
    if (!m_renderContext->makeCurrent(inst.surface->renderTarget())) {
      abortWithError(i18n::tr("bar.screenshot.overlay-alloc-failed"));
      return;
    }
    Renderer& renderer = inst.surface->renderTarget().renderer();

    const bool needsSceneBuild = inst.sceneRoot == nullptr
        || static_cast<std::uint32_t>(std::round(inst.sceneRoot->width())) != width
        || static_cast<std::uint32_t>(std::round(inst.sceneRoot->height())) != height;
    if (!needsSceneBuild) {
      updateSelectionVisuals();
      return;
    }

    UiPhaseScope layoutPhase(UiPhase::Layout);

    const auto w = static_cast<float>(width);
    const auto h = static_cast<float>(height);

    inst.sceneRoot = ui::node({
        .width = w,
        .height = h,
    });

    auto input = ui::inputArea({
        .acceptedButtons =
            modifierMode() ? InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}) : InputArea::buttonMask(BTN_LEFT),
        .cursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR,
    });

    if (m_fullscreenPick) {
      input->setOnClick([this, surfaceOutput = inst.output](const InputArea::PointerData& data) {
        if (data.pressed || data.button != BTN_LEFT) {
          return;
        }
        const auto* surfaceOut = m_wayland->findOutputByWl(surfaceOutput);
        if (surfaceOut == nullptr) {
          return;
        }
        const double globalX = static_cast<double>(surfaceOut->logicalX) + static_cast<double>(data.localX);
        const double globalY = static_cast<double>(surfaceOut->logicalY) + static_cast<double>(data.localY);
        wl_output* picked = outputAtGlobalPoint(*m_wayland, globalX, globalY);
        if (picked == nullptr) {
          picked = surfaceOutput;
        }
        DeferredCall::callLater([this, picked] { completeFullscreenPick(picked); });
      });
    } else {
      input->setOnPress([this, output = inst.output](const InputArea::PointerData& data) {
        if (data.button != BTN_LEFT && data.button != BTN_RIGHT) {
          return;
        }

        if (!data.pressed) {
          if (!m_dragging || data.button != m_dragButton) {
            return;
          }
          m_dragging = false;
          m_dragButton = 0;
          // completeSelection() tears down surfaces; defer past InputDispatcher::pointerButton.
          DeferredCall::callLater([this] { completeSelection(); });
          return;
        }

        if (m_dragging || m_selectionPending) {
          return;
        }

        const auto* out = m_wayland->findOutputByWl(output);
        if (out == nullptr) {
          return;
        }

        const double globalX = static_cast<double>(out->logicalX) + static_cast<double>(data.localX);
        const double globalY = static_cast<double>(out->logicalY) + static_cast<double>(data.localY);

        const DragMode pressMode = regionPressGesture({
            .confirming = m_confirming,
            .modifierMode = modifierMode(),
            .modifierHeld = modifierHeld(),
            .rightButton = data.button == BTN_RIGHT,
            .x = globalX,
            .y = globalY,
            .x0 = std::min(m_drag.startX, m_drag.currentX),
            .y0 = std::min(m_drag.startY, m_drag.currentY),
            .x1 = std::max(m_drag.startX, m_drag.currentX),
            .y1 = std::max(m_drag.startY, m_drag.currentY),
            .margin = std::max<double>(kRegionHandleMargin, m_selectionBorderWidth),
        });
        if (pressMode == DragMode::None) {
          return;
        }

        m_dragging = true;
        m_selectionPending = true;
        m_dragButton = data.button;
        if (pressMode == DragMode::NewSelection) {
          m_confirming = false;
        }
        m_drag.begin(pressMode, globalX, globalY, modifierMode());

        // Set the gesture cursor on press, without waiting for motion.
        applyCursorShape(regionCursorShape(m_drag.mode));
        updateSelectionVisuals();
        for (auto& instance : m_instances) {
          if (instance->surface != nullptr) {
            instance->surface->requestRedraw();
          }
        }
      });

      input->setOnMotion([this, output = inst.output, inputPtr = input.get()](const InputArea::PointerData& data) {
        const auto* out = m_wayland->findOutputByWl(output);
        if (out == nullptr) {
          return;
        }

        const double globalX = static_cast<double>(out->logicalX) + static_cast<double>(data.localX);
        const double globalY = static_cast<double>(out->logicalY) + static_cast<double>(data.localY);

        if (!m_dragging) {
          if (m_confirming) {
            if (modifierMode()) {
              // Modifier drives the gesture: move cursor while held, crosshair otherwise.
              inputPtr->setCursorShape(
                  modifierHeld() ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALL_SCROLL
                                 : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR
              );
            } else {
              // Default mode: preview the edge/corner hit zones on hover.
              const double x0 = std::min(m_drag.startX, m_drag.currentX);
              const double y0 = std::min(m_drag.startY, m_drag.currentY);
              const double x1 = std::max(m_drag.startX, m_drag.currentX);
              const double y1 = std::max(m_drag.startY, m_drag.currentY);

              DragMode hoverMode = hitTestSelection(
                  globalX, globalY, x0, y0, x1, y1, std::max<double>(kRegionHandleMargin, m_selectionBorderWidth)
              );
              inputPtr->setCursorShape(regionCursorShape(hoverMode));
            }
          } else {
            inputPtr->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR);
          }
          return;
        }

        m_drag.update(globalX, globalY, modifierMode());

        updateSelectionVisuals();
        for (auto& instance : m_instances) {
          if (instance->surface != nullptr) {
            instance->surface->requestRedraw();
          }
        }
      });
    }

    const auto* frozen = m_freezeScreen ? frozenImageForOutput(m_frozenScreenshots, inst.output) : nullptr;
    if (frozen != nullptr) {
      auto backdrop = ui::image({
          .fit = ImageFit::Stretch,
          .width = w,
          .height = h,
          .configure = [](Image& image) { image.setPosition(0.0F, 0.0F); },
      });
      if (!backdrop->setSourceRaw(
              renderer, frozen->rgba.data(), frozen->rgba.size(), frozen->width, frozen->height, frozen->width * 4,
              PixmapFormat::RGBA, false
          )) {
        kLog.warn("failed to upload frozen screenshot backdrop");
      }
      inst.backdrop = static_cast<Image*>(input->addChild(std::move(backdrop)));
    }

    inst.frame.build(*input, m_dimOpacity, m_selectionBorderWidth, !m_fullscreenPick);
    inst.input = input.get();
    inst.sceneRoot->addChild(std::move(input));

    if (m_fullscreenPick) {
      auto pickerBar = buildFullscreenPickerBar(*m_wayland, [this](wl_output* output) {
        DeferredCall::callLater([this, output] { completeFullscreenPick(output); });
      });
      Flex* pickerBarPtr = pickerBar.get();
      inst.sceneRoot->addChild(std::move(pickerBar));
      pickerBarPtr->layout(renderer);
      pickerBarPtr->setPosition((w - pickerBarPtr->width()) * 0.5F, Style::spaceMd);
    } else if (m_confirmRegion) {
      auto hintBar = buildConfirmHintBar(inst.confirmHintLabel);
      inst.confirmHint = hintBar.get();
      inst.sceneRoot->addChild(std::move(hintBar));
    }

    inst.surface->setSceneRoot(inst.sceneRoot.get());
    inst.inputDispatcher.setSceneRoot(inst.sceneRoot.get());
    inst.inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      if (m_wayland != nullptr) {
        m_wayland->setCursorShape(serial, shape);
      }
    });

    updateSelectionVisuals();
  }

  bool ScreenshotRegionOverlay::onPointerEvent(const PointerEvent& event) {
    if (!m_active) {
      return false;
    }

    Instance* target = nullptr;
    if (event.surface != nullptr) {
      for (auto& inst : m_instances) {
        if (inst != nullptr && inst->surface != nullptr && inst->surface->wlSurface() == event.surface) {
          target = inst.get();
          break;
        }
      }
    }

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

    const bool onTarget =
        event.surface != nullptr && target->surface != nullptr && event.surface == target->surface->wlSurface();

    switch (event.type) {
    case PointerEvent::Type::Enter:
      if (onTarget) {
        target->pointerInside = true;
        target->inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
      }
      return onTarget;
    case PointerEvent::Type::Leave:
      if (onTarget || target->pointerInside) {
        target->pointerInside = false;
        target->inputDispatcher.pointerLeave();
      }
      return onTarget || target->pointerInside;
    case PointerEvent::Type::Motion:
      if (onTarget) {
        target->pointerInside = true;
      }
      if (onTarget || target->pointerInside) {
        target->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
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
      const bool pressed = event.pressed;
      return target->inputDispatcher.pointerButton(
          static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, pressed, event.serial, event.time,
          event.touch
      );
    }
    case PointerEvent::Type::Axis:
      if (onTarget || target->pointerInside) {
        return target->inputDispatcher.pointerAxis(
            static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
            event.axisDiscrete, event.axisValue120, event.axisLines
        );
      }
      return false;
    }

    return false;
  }

  void ScreenshotRegionOverlay::onKeyboardEvent(const KeyboardEvent& event) {
    if (!m_active) {
      return;
    }

    if (m_regionModifierSpace && KeySymbol::isSpace(event.sym)) {
      setSpaceHeld(true);
      return;
    }

    // Whichever Pollen Desktop surface holds the keyboard: on niri an older exclusive panel such as the
    // launcher keeps it under the overlay, and the keys must still act here, not there (#4641).
    if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
      cancelSelection();
      return;
    }
    if (m_confirming) {
      if (KeybindMatcher::matches(KeybindAction::Copy, event.sym, event.modifiers)) {
        confirmPendingSelection(ConfirmAction::ForceClipboard);
        return;
      }
      if (KeybindMatcher::matches(KeybindAction::Save, event.sym, event.modifiers)) {
        confirmPendingSelection(ConfirmAction::ForceSave);
        return;
      }
      if (isRegionConfirmKey(event.sym, m_regionModifierSpace)) {
        confirmPendingSelection(ConfirmAction::None);
        return;
      }
    }
    if (KeybindMatcher::matches(KeybindAction::SelectAll, event.sym, event.modifiers)) {
      selectEntireDesktop();
    }
  }

  bool ScreenshotRegionOverlay::onKeyRelease(const KeyboardEvent& event) {
    if (!m_active || !m_regionModifierSpace || !KeySymbol::isSpace(event.sym)) {
      return false;
    }
    setSpaceHeld(false);
    return true;
  }

  void ScreenshotRegionOverlay::abortWithError(const std::string& message) {
    if (!m_active) {
      return;
    }
    // Stop further frames from re-triggering the abort while teardown is pending.
    m_active = false;
    kLog.warn("aborting screenshot region overlay: {}", message);
    FailureCallback onFailure = m_onFailure;
    // Defer past the surface's prepareFrame callback before destroying its surfaces.
    DeferredCall::callLater([this, onFailure, message] {
      cancel();
      if (onFailure) {
        onFailure(message);
      }
    });
  }

  void ScreenshotRegionOverlay::updateSelectionVisuals() {
    if (!m_dragging && !m_confirming) {
      for (auto& inst : m_instances) {
        if (inst->surface != nullptr) {
          inst->frame.clear(static_cast<float>(inst->surface->width()), static_cast<float>(inst->surface->height()));
        }
        if (inst->confirmHint != nullptr) {
          inst->confirmHint->setVisible(false);
        }
      }
      return;
    }

    const int globalX0 = static_cast<int>(std::floor(std::min(m_drag.startX, m_drag.currentX)));
    const int globalY0 = static_cast<int>(std::floor(std::min(m_drag.startY, m_drag.currentY)));
    const int globalX1 = static_cast<int>(std::ceil(std::max(m_drag.startX, m_drag.currentX)));
    const int globalY1 = static_cast<int>(std::ceil(std::max(m_drag.startY, m_drag.currentY)));

    // The badge reports the saved file's dimensions: one touched output's crop passes through,
    // several compose onto a uniform-density canvas. Decide over every output. Odd transforms
    // swap the mode axes relative to the oriented frame.
    const RegionCanvasSize canvas = selectionCanvasSize(*m_wayland, globalX0, globalY0, globalX1, globalY1);

    char dimensionText[32];
    std::snprintf(dimensionText, sizeof(dimensionText), "%dx%d", canvas.width, canvas.height);

    for (auto& inst : m_instances) {
      if (!inst->frame.hasSelection() || inst->surface == nullptr) {
        continue;
      }
      const auto surfaceW = static_cast<float>(inst->surface->width());
      const auto surfaceH = static_cast<float>(inst->surface->height());
      const auto* out = m_wayland->findOutputByWl(inst->output);
      if (out == nullptr) {
        inst->frame.clear(surfaceW, surfaceH);
        continue;
      }

      const int outLeft = out->logicalX;
      const int outTop = out->logicalY;
      const int outRight = out->logicalX + out->logicalWidth;
      const int outBottom = out->logicalY + out->logicalHeight;

      const int ix0 = std::max(globalX0, outLeft);
      const int iy0 = std::max(globalY0, outTop);
      const int ix1 = std::min(globalX1, outRight);
      const int iy1 = std::min(globalY1, outBottom);
      if (ix1 <= ix0 || iy1 <= iy0) {
        inst->frame.clear(surfaceW, surfaceH);
        continue;
      }

      // Snap the hole to device pixels. At fractional scales a logical edge can
      // land mid-pixel, where the abutting strips each get partial AA coverage
      // and their blended alpha falls short of the scrim, leaving a faint seam.
      const float pixelScale = std::max(1.0F, inst->surface->effectiveBufferScale());
      const auto snapToDevicePixel = [pixelScale](int logical) {
        return std::round(static_cast<float>(logical) * pixelScale) / pixelScale;
      };
      const float holeX0 = snapToDevicePixel(ix0 - outLeft);
      const float holeY0 = snapToDevicePixel(iy0 - outTop);
      const float holeX1 = snapToDevicePixel(ix1 - outLeft);
      const float holeY1 = snapToDevicePixel(iy1 - outTop);
      inst->frame.showHole(surfaceW, surfaceH, holeX0, holeY0, holeX1, holeY1);

      if (m_renderContext != nullptr) {
        const bool badgeOnOutput = m_drag.cursorX >= outLeft
            && m_drag.cursorX < outRight
            && m_drag.cursorY >= outTop
            && m_drag.cursorY < outBottom;
        if (m_dragging && m_drag.mode != DragMode::Move && badgeOnOutput && m_showRegionDimensions) {
          inst->frame.showBadge(inst->surface->renderTarget().renderer(), dimensionText, surfaceW, surfaceH);
        } else {
          inst->frame.hideBadge();
        }
      }
    }

    if (m_renderContext != nullptr) {
      for (auto& inst : m_instances) {
        if (inst->confirmHint == nullptr || inst->surface == nullptr) {
          continue;
        }
        const bool showHint = m_confirming && m_showRegionHint;
        inst->confirmHint->setVisible(showHint);
        if (!showHint) {
          continue;
        }
        if (inst->confirmHintLabel != nullptr) {
          inst->confirmHintLabel->setText(
              i18n::tr(
                  m_regionModifierSpace ? "bar.screenshot.confirm-region-space" : "bar.screenshot.confirm-region",
                  "copy", m_copyKeybindLabel, "save", m_saveKeybindLabel, "cancel", m_cancelKeybindLabel
              )
          );
        }
        const auto surfaceW = static_cast<float>(inst->surface->width());
        const auto surfaceH = static_cast<float>(inst->surface->height());
        Renderer& renderer = inst->surface->renderTarget().renderer();
        inst->confirmHint->layout(renderer);
        const float y = std::max(Style::spaceMd, surfaceH - inst->confirmHint->height() - Style::spaceMd);
        inst->confirmHint->setPosition((surfaceW - inst->confirmHint->width()) * 0.5F, y);
      }
    }
  }

  void ScreenshotRegionOverlay::completeSelection() {
    m_dragging = false;
    m_selectionPending = false;
    const int globalX0 = static_cast<int>(std::floor(std::min(m_drag.startX, m_drag.currentX)));
    const int globalY0 = static_cast<int>(std::floor(std::min(m_drag.startY, m_drag.currentY)));
    const int globalX1 = static_cast<int>(std::ceil(std::max(m_drag.startX, m_drag.currentX)));
    const int globalY1 = static_cast<int>(std::ceil(std::max(m_drag.startY, m_drag.currentY)));
    const int width = globalX1 - globalX0;
    const int height = globalY1 - globalY0;

    if (width < 2 || height < 2) {
      m_active = false;
      destroySurfaces();
      if (m_onComplete) {
        m_onComplete(std::nullopt, nullptr, ConfirmAction::None);
      }
      return;
    }

    if (m_confirmRegion) {
      m_confirming = true;
      m_drag.startX = static_cast<double>(globalX0);
      m_drag.startY = static_cast<double>(globalY0);
      m_drag.currentX = static_cast<double>(globalX1);
      m_drag.currentY = static_cast<double>(globalY1);
      updateSelectionVisuals();
      for (auto& instance : m_instances) {
        if (instance->surface != nullptr) {
          instance->surface->requestRedraw();
        }
      }
      return;
    }

    m_active = false;
    destroySurfaces();

    LogicalRect region{
        .x = globalX0,
        .y = globalY0,
        .width = width,
        .height = height,
    };
    if (m_onComplete) {
      m_onComplete(region, nullptr, ConfirmAction::None);
    }
  }

  void ScreenshotRegionOverlay::selectEntireDesktop() {
    if (!m_active || m_fullscreenPick || m_wayland == nullptr) {
      return;
    }
    const auto bounds = globalDesktopBounds(*m_wayland);
    if (!bounds.has_value() || bounds->width < 2 || bounds->height < 2) {
      return;
    }
    m_dragging = false;
    m_drag.mode = DragMode::None;
    m_drag.startX = static_cast<double>(bounds->x);
    m_drag.startY = static_cast<double>(bounds->y);
    m_drag.currentX = static_cast<double>(bounds->x + bounds->width);
    m_drag.currentY = static_cast<double>(bounds->y + bounds->height);
    completeSelection();
  }

  void ScreenshotRegionOverlay::confirmPendingSelection(ConfirmAction action) {
    if (!m_active || !m_confirming) {
      return;
    }

    const int globalX0 = static_cast<int>(std::floor(std::min(m_drag.startX, m_drag.currentX)));
    const int globalY0 = static_cast<int>(std::floor(std::min(m_drag.startY, m_drag.currentY)));
    const int globalX1 = static_cast<int>(std::ceil(std::max(m_drag.startX, m_drag.currentX)));
    const int globalY1 = static_cast<int>(std::ceil(std::max(m_drag.startY, m_drag.currentY)));
    const int width = globalX1 - globalX0;
    const int height = globalY1 - globalY0;

    m_confirming = false;
    m_active = false;
    destroySurfaces();

    if (width < 2 || height < 2) {
      if (m_onComplete) {
        m_onComplete(std::nullopt, nullptr, ConfirmAction::None);
      }
      return;
    }

    LogicalRect region{
        .x = globalX0,
        .y = globalY0,
        .width = width,
        .height = height,
    };
    if (m_onComplete) {
      m_onComplete(region, nullptr, action);
    }
  }

  void ScreenshotRegionOverlay::completeFullscreenPick(wl_output* output) {
    if (!m_active || output == nullptr || m_wayland == nullptr) {
      if (m_onComplete) {
        m_onComplete(std::nullopt, nullptr, ConfirmAction::None);
      }
      return;
    }

    const auto* out = m_wayland->findOutputByWl(output);
    if (out == nullptr) {
      m_active = false;
      destroySurfaces();
      if (m_onComplete) {
        m_onComplete(std::nullopt, nullptr, ConfirmAction::None);
      }
      return;
    }

    m_active = false;
    destroySurfaces();

    LogicalRect region{
        .x = 0,
        .y = 0,
        .width = out->logicalWidth,
        .height = out->logicalHeight,
    };
    if (m_onComplete) {
      m_onComplete(region, output, ConfirmAction::None);
    }
  }

} // namespace capture
