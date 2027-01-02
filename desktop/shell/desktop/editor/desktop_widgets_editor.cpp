#include "shell/desktop/editor/desktop_widgets_editor.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "render/render_context.h"
#include "render/scene/input_area.h"
#include "shell/bar/bar.h"
#include "shell/control_center/home_editor.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wallpaper/wallpaper.h"
#include "time/time_format.h"
#include "wayland/layer_shell.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

void DesktopWidgetsEditor::initialize(const DesktopWidgetServices& services) {
  m_wayland = &services.wayland;
  m_config = services.config;
  m_wallpaper = services.wallpaper;
  m_bar = &services.bar;
  m_controlCenter = &services.controlCenter;
  m_setDesktopEditing = services.setDesktopEditing;
  m_renderContext = services.renderContext;
  m_factory = std::make_unique<DesktopWidgetFactory>(services.runtime);
}

void DesktopWidgetsEditor::setExitRequestedCallback(std::function<void(bool)> callback) {
  m_exitRequestedCallback = std::move(callback);
}

DesktopWidgetsEditor::~DesktopWidgetsEditor() { close(); }

void DesktopWidgetsEditor::open(const DesktopWidgetsConfig& snapshot) {
  if (isOpen() || !m_wayland || !m_renderContext || !m_config) {
    return;
  }
  m_session = std::make_shared<int>(0);
  m_base = m_config->desktopWidgetsBase();
  m_original = snapshot;
  m_mode = snapshot.enabled ? Mode::Desktop : Mode::Bars;
  const auto& home = m_config->config().controlCenter;
  m_homeEdits = {home, home};
  m_snapshot = snapshot;
  m_activeOutput = m_wayland->lastPointerOutput();
  onKeyboardModifiers(m_wayland->keyboardModifiers());
  syncSurfaces();
  if (m_surfaces.empty()) {
    close();
    return;
  }
  if (m_wallpaper) {
    m_wallpaperConnection = m_wallpaper->changed().connect([this] {
      for (auto& overlay : m_surfaces) {
        if (overlay->sceneRoot) {
          overlay->syncWallpaper(*this);
          overlay->surface->requestRedraw();
        }
      }
    });
  }
}

void DesktopWidgetsEditor::close() {
  if (!isOpen()) {
    return;
  }
  m_session.reset();
  m_wallpaperConnection.disconnect();
  m_fileChooser.cancel();
  m_choosingFile = false;
  m_surfaces.clear();
  syncEditing(false);
  if (m_config->clearBarPreview()) {
    m_bar->reload();
  }
  m_activeOutput = nullptr;
  m_drag = {};
  clearSelection();
  m_inspectorOpen = false;
  m_widgetClipboard.clear();
  m_pasteCount = 0;
  m_saveError.reset();
  m_base = {};
  m_original = {};
  m_snapshot = {};
  m_homeEdits = {};
}

void DesktopWidgetsEditor::deferEditorMutation(std::function<void()> action) {
  DeferredCall::callLater([session = std::weak_ptr(m_session), action = std::move(action)] {
    if (!session.expired()) {
      action();
    }
  });
}

void DesktopWidgetsEditor::openFileChooser(
    FileChooser::Options options, std::function<void(FileChooser::Result)> callback
) {
  // Leave the input dispatcher's stack before destroying its surface. No layer may steal the portal's focus.
  deferEditorMutation([this, options = std::move(options), callback = std::move(callback)] mutable {
    m_choosingFile = true;
    m_surfaces.clear();
    syncEditing(false);
    m_fileChooser.open(
        std::move(options),
        [this, session = std::weak_ptr(m_session), callback = std::move(callback)](FileChooser::Result result) {
          if (session.expired()) {
            return;
          }
          m_choosingFile = false;
          onKeyboardModifiers(m_wayland->keyboardModifiers());
          syncSurfaces();
          callback(std::move(result));
        }
    );
  });
}

void DesktopWidgetsEditor::requestExit(bool discard) {
  deferEditorMutation([this, discard] {
    if (m_exitRequestedCallback) {
      m_exitRequestedCallback(discard);
    }
  });
}

void DesktopWidgetsEditor::showSaveError(std::string error) {
  m_saveError = std::move(error);
  requestLayout();
}

void DesktopWidgetsEditor::refreshWidgets() {
  for (auto& overlay : m_surfaces) {
    overlay->clearScene();
  }
  requestLayout();
}

void DesktopWidgetsEditor::clearSelection() {
  m_selectedWidgetIds.clear();
  m_selectedWidgetId.clear();
}

void DesktopWidgetsEditor::setSingleSelection(const std::string& id) {
  m_selectedWidgetIds.clear();
  if (!id.empty()) {
    m_selectedWidgetIds.insert(id);
  }
  m_selectedWidgetId = id;
}

bool DesktopWidgetsEditor::isWidgetSelected(const std::string& id) const { return m_selectedWidgetIds.contains(id); }

void DesktopWidgetsEditor::handleWidgetPress(const std::string& id) {
  const bool ctrlHeld = m_ctrlHeld;

  bool selectionChanged = m_selectedWidgetId != id;

  if (ctrlHeld) {
    if (isWidgetSelected(id)) {
      m_selectedWidgetIds.erase(id);
      if (m_selectedWidgetId == id) {
        m_selectedWidgetId = m_selectedWidgetIds.empty() ? "" : *m_selectedWidgetIds.begin();
      }
    } else {
      m_selectedWidgetIds.insert(id);
      m_selectedWidgetId = id;
    }
    selectionChanged = true;
  } else if (!isWidgetSelected(id)) {
    setSingleSelection(id);
    selectionChanged = true;
  } else {
    m_selectedWidgetId = id;
  }

  if (selectionChanged) {
    requestLayout();
  }
  if (isWidgetSelected(id)) {
    startDrag(DragMode::Move, id);
  }
}

float DesktopWidgetsEditor::widgetContentScale() const {
  const float baseUiScale = m_config != nullptr ? m_config->config().accessibility.uiScale : 1.0F;
  return desktop_widgets::widgetContentScale(baseUiScale);
}

void DesktopWidgetsEditor::activateOutput(wl_output* output) {
  for (const auto& overlay : m_surfaces) {
    if (overlay->output == m_activeOutput) {
      overlay->inputDispatcher.setFocus(nullptr);
      overlay->surface->setKeyboardInteractivity(LayerShellKeyboard::None);
    }
  }
  m_activeOutput = output;
  for (const auto& overlay : m_surfaces) {
    if (overlay->output == output) {
      overlay->surface->setKeyboardInteractivity(LayerShellKeyboard::Exclusive);
      if (m_inspectorOpen && overlay->sceneRoot) {
        overlay->sceneRebuildRequested = true;
        overlay->surface->requestLayout();
      }
      break;
    }
  }
}

void DesktopWidgetsEditor::syncEditing(bool open) {
  m_setDesktopEditing(open);
  m_bar->setDesktopEditing(!open ? BarEditMode::Off : m_mode == Mode::Bars ? BarEditMode::Bars : BarEditMode::Desktop);
}

void DesktopWidgetsEditor::setMode(Mode mode) {
  if (m_mode == mode || m_drag.mode != DragMode::None) {
    return;
  }
  m_mode = mode;
  m_inspectorOpen = false;
  for (auto& overlay : m_surfaces) {
    overlay->toolbarMenu = ToolbarMenu::Closed;
    overlay->lastClickedWidget.clear();
  }
  syncEditing(true);
  requestLayout();
}

void DesktopWidgetsEditor::syncSurfaces() {
  if (m_choosingFile) {
    return;
  }
  const auto& outputs = m_wayland->outputs();
  std::erase_if(m_surfaces, [&outputs](const auto& overlay) {
    const auto* output = outputs.find(overlay->output);
    return !output
        || !desktop_widgets::usableOutput(*output)
        || desktop_widgets::outputKey(*output) != overlay->outputName
        || !overlay->surface->isRunning();
  });
  const auto retained = m_surfaces.size();
  for (const auto& output : outputs) {
    if (desktop_widgets::usableOutput(output) && !std::ranges::any_of(m_surfaces, [&output](const auto& overlay) {
          return overlay->output == output.output;
        })) {
      createSurface(output);
    }
  }
  // Umbriel stacks newly created overlays above existing ones, including on hotplug.
  if (m_surfaces.size() > retained) {
    syncEditing(true);
  }
  if (!m_surfaces.empty()
      && !std::ranges::any_of(m_surfaces, [this](const auto& overlay) { return overlay->output == m_activeOutput; })) {
    activateOutput(m_surfaces.front()->output);
  }
}

void DesktopWidgetsEditor::createSurface(const WaylandOutput& output) {
  auto surfaceConfig = LayerSurfaceConfig{
      .nameSpace = "pollen-desktop-widgets-editor",
      .layer = LayerShellLayer::Overlay,
      .anchor = LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
      .width = 0,
      .height = 0,
      .exclusiveZone = -1,
      .keyboard = output.output == m_activeOutput ? LayerShellKeyboard::Exclusive : LayerShellKeyboard::None,
      .defaultWidth = static_cast<std::uint32_t>(output.effectiveLogicalWidth()),
      .defaultHeight = static_cast<std::uint32_t>(output.effectiveLogicalHeight()),
  };

  auto overlay = std::make_unique<OverlaySurface>();
  overlay->outputName = desktop_widgets::outputKey(output);
  overlay->output = output.output;
  overlay->surface = std::make_unique<LayerSurface>(*m_wayland, std::move(surfaceConfig));
  overlay->surface->setRenderContext(m_renderContext);
  overlay->surface->setAnimationManager(&overlay->animations);
  overlay->inputDispatcher.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_wayland->setCursorShape(serial, shape);
  });

  auto* rawOverlay = overlay.get();
  overlay->surface->setConfigureCallback([this, rawOverlay](std::uint32_t width, std::uint32_t height) {
    if (rawOverlay->sceneRoot
        && (rawOverlay->sceneRoot->width() != static_cast<float>(width)
            || rawOverlay->sceneRoot->height() != static_cast<float>(height))) {
      m_drag = {};
      requestLayout();
    } else {
      rawOverlay->surface->requestLayout();
    }
  });
  overlay->surface->setClosedCallback([this] { deferEditorMutation([this] { onOutputChange(); }); });
  overlay->surface->setPrepareFrameCallback([this, rawOverlay](bool needsUpdate, bool needsLayout) {
    prepareFrame(*rawOverlay, needsUpdate, needsLayout);
  });
  overlay->inputDispatcher.setHoverChangeCallback([rawOverlay](InputArea* /*old*/, InputArea* next) {
    TooltipManager::instance().onHoverChange(next, rawOverlay->surface->layerSurface(), rawOverlay->output);
  });
  overlay->surface->setFrameTickCallback([this, rawOverlay](float deltaMs) {
    if (m_renderContext == nullptr || rawOverlay->surface == nullptr) {
      return;
    }
    m_renderContext->makeCurrent(rawOverlay->surface->renderTarget());
    Renderer& renderer = rawOverlay->surface->renderTarget().renderer();
    if (rawOverlay->home && rawOverlay->home->scrollOnDrag(m_currentEventSceneX, m_currentEventSceneY, deltaMs)) {
      rawOverlay->surface->requestFrameTick();
    }
    for (auto& [id, view] : rawOverlay->views) {
      (void)id;
      if (view.widget != nullptr && view.widget->needsFrameTick()) {
        view.widget->onFrameTick(deltaMs, renderer);
      }
    }
  });

  if (!overlay->surface->initialize(output.output)) {
    Logger("desktop").warn("Failed to create desktop widget editor on {}", overlay->outputName);
    return;
  }

  overlay->surface->setOpaque(true);
  overlay->selectPopup = std::make_unique<SelectDropdownPopup>(*m_wayland, *m_renderContext);
  overlay->selectPopup->setParent(
      LayerShell::popupAttach(overlay->surface->layerSurface()), overlay->surface->wlSurface(), overlay->output
  );
  overlay->inputDispatcher.setTextInputContext(overlay->surface->wlSurface(), m_wayland->textInputService());
  m_surfaces.push_back(std::move(overlay));
}

std::optional<LayerPopupParentContext>
DesktopWidgetsEditor::overlayPopupParentContext(const OverlaySurface& surface) const {
  if (!isOpen() || surface.surface == nullptr) {
    return std::nullopt;
  }

  zwlr_layer_surface_v1* layerSurface = surface.surface->layerSurface();
  const std::uint32_t width = surface.surface->width();
  const std::uint32_t height = surface.surface->height();
  if (layerSurface == nullptr || width == 0 || height == 0) {
    return std::nullopt;
  }

  return LayerPopupParentContext{
      .surface = surface.surface->wlSurface(),
      .attach = LayerShell::popupAttach(layerSurface),
      .output = surface.output,
      .width = width,
      .height = height,
  };
}

std::optional<LayerPopupParentContext> DesktopWidgetsEditor::popupParentContextForSurface(wl_surface* surface) const {
  if (surface == nullptr) {
    return std::nullopt;
  }
  const OverlaySurface* overlay = findSurface(surface);
  return overlay != nullptr ? overlayPopupParentContext(*overlay) : std::nullopt;
}

std::optional<LayerPopupParentContext> DesktopWidgetsEditor::fallbackPopupParentContext() const {
  if (!isOpen() || m_surfaces.empty()) {
    return std::nullopt;
  }

  if (m_wayland != nullptr) {
    if (const OverlaySurface* overlay = findSurface(m_wayland->lastPointerSurface()); overlay != nullptr) {
      if (auto context = overlayPopupParentContext(*overlay); context.has_value()) {
        return context;
      }
    }
    if (const OverlaySurface* overlay = findSurface(m_wayland->lastKeyboardSurface()); overlay != nullptr) {
      if (auto context = overlayPopupParentContext(*overlay); context.has_value()) {
        return context;
      }
    }
  }

  for (const auto& overlay : m_surfaces) {
    if (auto context = overlayPopupParentContext(*overlay); context.has_value()) {
      return context;
    }
  }
  return std::nullopt;
}

DesktopWidgetsEditor::OverlaySurface* DesktopWidgetsEditor::findSurface(wl_surface* surface) {
  return const_cast<OverlaySurface*>(std::as_const(*this).findSurface(surface));
}

const DesktopWidgetsEditor::OverlaySurface* DesktopWidgetsEditor::findSurface(wl_surface* surface) const {
  for (const auto& overlay : m_surfaces) {
    if (overlay->surface != nullptr && overlay->surface->wlSurface() == surface) {
      return overlay.get();
    }
  }
  return nullptr;
}

DesktopWidgetsEditor::OverlaySurface* DesktopWidgetsEditor::findSurface(const std::string& outputName) {
  for (auto& overlay : m_surfaces) {
    if (overlay->outputName == outputName) {
      return overlay.get();
    }
  }
  return nullptr;
}

DesktopWidgetsEditor::OverlaySurface* DesktopWidgetsEditor::findSurfaceForWidget(const std::string& widgetId) {
  for (auto& overlay : m_surfaces) {
    if (overlay->views.contains(widgetId)) {
      return overlay.get();
    }
  }
  return nullptr;
}

DesktopWidgetsEditor::EditorWidgetView* DesktopWidgetsEditor::findView(const std::string& id) {
  for (auto& overlay : m_surfaces) {
    const auto it = overlay->views.find(id);
    if (it != overlay->views.end()) {
      return &it->second;
    }
  }
  return nullptr;
}

DesktopWidgetState* DesktopWidgetsEditor::findWidgetState(const std::string& id) {
  return const_cast<DesktopWidgetState*>(std::as_const(*this).findWidgetState(id));
}

const DesktopWidgetState* DesktopWidgetsEditor::findWidgetState(const std::string& id) const {
  for (const auto& widget : m_snapshot.widgets()) {
    if (widget.id == id) {
      return &widget;
    }
  }
  return nullptr;
}

bool DesktopWidgetsEditor::shouldSnap() const {
  return (m_snapshot.grid.visible != m_shiftHeld) && m_snapshot.grid.cellSize > 0;
}

bool DesktopWidgetsEditor::onPointerEvent(const PointerEvent& event) {
  if (!isOpen()) {
    return false;
  }

  wl_surface* eventSurface = event.surface;
  if (eventSurface == nullptr && m_wayland != nullptr) {
    // wl_pointer.motion does not carry the surface; reuse the seat's current
    // pointer focus so drags continue after the initial press.
    eventSurface = m_wayland->lastPointerSurface();
  }

  for (auto& s : m_surfaces) {
    if (s->selectPopup != nullptr && s->selectPopup->isSelectDropdownOpen()) {
      if (s->selectPopup->onPointerEvent(event)) {
        return true;
      }
      if (event.type == PointerEvent::Type::Button && event.pressed) {
        s->selectPopup->closeSelectDropdown();
        return true;
      }
    }
  }

  OverlaySurface* surface = findSurface(eventSurface);
  if (surface == nullptr) {
    if (m_mode != Mode::Bars
        && event.type == PointerEvent::Type::Button
        && event.pressed
        && (event.button == BTN_LEFT || event.button == BTN_RIGHT)
        && m_bar->popupParentContextForSurface(eventSurface)) {
      setMode(Mode::Bars);
      return true;
    }
    return false;
  }

  m_currentEventSceneX = static_cast<float>(event.sx);
  m_currentEventSceneY = static_cast<float>(event.sy);
  // Pointer grabs normally keep source-local coordinates, but touch can switch surfaces.
  if (m_drag.mode != DragMode::None && surface->outputName != m_drag.surfaceOutputName) {
    const auto* from = m_wayland->outputs().find(surface->output);
    const auto* to = desktop_widgets::findOutputByKey(*m_wayland, m_drag.surfaceOutputName);
    if (from && to) {
      m_currentEventSceneX += static_cast<float>(from->logicalX) - static_cast<float>(to->logicalX);
      m_currentEventSceneY += static_cast<float>(from->logicalY) - static_cast<float>(to->logicalY);
    }
  }

  if (surface->home && surface->sceneRoot && !surface->sceneRebuildRequested && m_drag.mode == DragMode::None) {
    auto& home = *surface->home;
    const bool captured = home.active();
    if (captured
        || (!surface->inputDispatcher.pointerCaptured()
            && !surface->toolbar->containsScenePoint(m_currentEventSceneX, m_currentEventSceneY))) {
      if (home.onPointerEvent(event)) {
        requestLayout();
        return true;
      }
      if (captured || home.active()) {
        if (event.type == PointerEvent::Type::Motion) {
          surface->surface->requestFrameTick();
        }
        surface->surface->requestRedraw();
        return true;
      }
    }
  }

  switch (event.type) {
  case PointerEvent::Type::Enter:
    if (m_drag.mode == DragMode::None && m_activeOutput != surface->output) {
      activateOutput(surface->output);
    }
    surface->inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
    break;
  case PointerEvent::Type::Leave:
    surface->inputDispatcher.pointerLeave();
    break;
  case PointerEvent::Type::Motion:
    surface->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
    // A cross-output drag can replace the originally captured node.
    if (m_drag.mode != DragMode::None) {
      updateDrag();
    }
    break;
  case PointerEvent::Type::Button:
    if (event.pressed && m_activeOutput != surface->output) {
      activateOutput(surface->output);
    }
    surface->inputDispatcher.pointerButton(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, event.pressed, event.serial,
        event.time, event.touch
    );
    if (event.pressed && (event.button != BTN_LEFT || m_drag.mode != DragMode::Move || m_ctrlHeld)) {
      surface->lastClickedWidget.clear();
    }
    if (!event.pressed && m_drag.mode != DragMode::None && event.button == BTN_LEFT) {
      const auto nearRelease = [this](float x, float y) {
        return std::abs(m_currentEventSceneX - x) <= 6.0F && std::abs(m_currentEventSceneY - y) <= 6.0F;
      };
      if (m_drag.mode == DragMode::Move && !m_ctrlHeld && nearRelease(m_drag.startSceneX, m_drag.startSceneY)) {
        if (surface->lastClickedWidget == m_drag.widgetId
            && event.time - surface->lastClickTime <= 400U
            && nearRelease(surface->lastClickX, surface->lastClickY)) {
          setSingleSelection(m_drag.widgetId);
          m_inspectorOpen = true;
          surface->lastClickedWidget.clear();
        } else {
          surface->lastClickedWidget = m_drag.widgetId;
          surface->lastClickTime = event.time;
          surface->lastClickX = m_currentEventSceneX;
          surface->lastClickY = m_currentEventSceneY;
        }
      } else {
        surface->lastClickedWidget.clear();
      }
      finishDrag();
    }
    break;
  case PointerEvent::Type::Axis:
    surface->inputDispatcher.pointerAxis(
        static_cast<float>(event.sx), static_cast<float>(event.sy), event.axis, event.axisSource, event.axisValue,
        event.axisDiscrete, event.axisValue120, event.axisLines, event.axisGestureSerial
    );
    break;
  }

  if (surface->sceneRoot != nullptr && (surface->sceneRoot->layoutDirty() || surface->sceneRoot->paintDirty())) {
    if (surface->sceneRoot->layoutDirty()) {
      surface->surface->requestLayout();
    } else {
      surface->surface->requestRedraw();
    }
  }

  return true;
}

void DesktopWidgetsEditor::onKeyboardModifiers(std::uint32_t modifiers) {
  if (!isOpen()) {
    return;
  }

  m_shiftHeld = (modifiers & KeyMod::Shift) != 0;
  m_ctrlHeld = (modifiers & KeyMod::Ctrl) != 0;
  m_altHeld = (modifiers & KeyMod::Alt) != 0;
}

bool DesktopWidgetsEditor::onKeyboardEvent(const KeyboardEvent& event) {
  if (!isOpen() || m_wayland == nullptr) {
    return false;
  }

  wl_surface* keyboardSurface = m_wayland->lastKeyboardSurface();
  if (keyboardSurface == nullptr) {
    return false;
  }

  OverlaySurface* keySurface = findSurface(keyboardSurface);
  if (keySurface == nullptr) {
    for (auto& surface : m_surfaces) {
      if (surface->selectPopup != nullptr
          && surface->selectPopup->isSelectDropdownOpen()
          && surface->selectPopup->wlSurface() == keyboardSurface) {
        keySurface = surface.get();
        break;
      }
    }
  }
  if (keySurface == nullptr) {
    return false;
  }

  if (keySurface->selectPopup != nullptr && keySurface->selectPopup->isSelectDropdownOpen()) {
    keySurface->selectPopup->onKeyboardEvent(event);
    return true;
  }

  keySurface->inputDispatcher.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  InputArea* focused = keySurface->inputDispatcher.focusedArea();

  if (!event.pressed || event.preedit) {
    return true;
  }

  if (KeybindMatcher::matches(KeybindAction::Cancel, event.sym, event.modifiers)) {
    for (auto& surface : m_surfaces) {
      surface->inputDispatcher.setFocus(nullptr);
    }
    if (keySurface->toolbarMenu != ToolbarMenu::Closed) {
      keySurface->setToolbarMenu(ToolbarMenu::Closed);
      return true;
    }
    requestExit();
    return true;
  }

  if (m_mode != Mode::Desktop || focused != nullptr || m_drag.mode != DragMode::None) {
    return true;
  }
  if (KeySymbol::isBackspaceOrDelete(event.sym)) {
    removeSelectedWidget();
    return true;
  }

  if ((event.modifiers & KeyMod::Ctrl) != 0) {
    if (event.sym == XKB_KEY_c
        || event.sym == XKB_KEY_C
        || event.utf32 == static_cast<std::uint32_t>('c')
        || event.utf32 == static_cast<std::uint32_t>('C')) {
      copySelectedWidgets();
      return true;
    }
    if (event.sym == XKB_KEY_v
        || event.sym == XKB_KEY_V
        || event.utf32 == static_cast<std::uint32_t>('v')
        || event.utf32 == static_cast<std::uint32_t>('V')) {
      pasteWidgets();
      return true;
    }
  }

  if (event.sym == XKB_KEY_g
      || event.sym == XKB_KEY_G
      || event.utf32 == static_cast<std::uint32_t>('g')
      || event.utf32 == static_cast<std::uint32_t>('G')) {
    m_snapshot.grid.visible = !m_snapshot.grid.visible;
    requestLayout();
    return true;
  }

  return true;
}

void DesktopWidgetsEditor::onOutputChange() {
  if (!isOpen()) {
    return;
  }
  m_drag = {};
  syncSurfaces();
  requestLayout();
}

bool DesktopWidgetsEditor::OverlaySurface::wantsSecondTicks() const {
  return home || std::ranges::any_of(views, [](const auto& entry) { return entry.second.widget->wantsSecondTicks(); });
}

bool DesktopWidgetsEditor::wantsSecondTicks() const {
  return std::ranges::any_of(m_surfaces, [](const auto& surface) { return surface->wantsSecondTicks(); });
}

void DesktopWidgetsEditor::onSecondTick() {
  if (!isOpen() || m_drag.mode != DragMode::None) {
    return;
  }

  const bool minuteBoundary = formatLocalTime("%S") == "00";

  for (auto& surface : m_surfaces) {
    if (surface->surface == nullptr) {
      continue;
    }
    if (minuteBoundary) {
      surface->surface->requestUpdate();
    } else if (surface->wantsSecondTicks()) {
      surface->surface->requestUpdateOnly();
    }
  }
}

void DesktopWidgetsEditor::requestLayout() {
  for (auto& surface : m_surfaces) {
    if (surface->surface != nullptr) {
      surface->sceneRebuildRequested = true;
      surface->surface->requestLayout();
    }
  }
}

void DesktopWidgetsEditor::requestUpdate() {
  for (auto& surface : m_surfaces) {
    if (surface->surface != nullptr) {
      surface->surface->requestUpdateOnly();
    }
  }
}

void DesktopWidgetsEditor::requestRedraw() {
  for (auto& surface : m_surfaces) {
    if (surface->surface != nullptr) {
      surface->surface->requestRedraw();
    }
  }
}
