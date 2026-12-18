#include "window/settings_window.h"

#include "controls/ui_parts.h"
#include "core/files/resource_paths.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "render/render_context.h"
#include "shortcuts/shortcut_inhibit.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "umbriel/store.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "window/decoration.h"
#include "window/preview.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
  namespace {
    using namespace parts;
    constexpr float kRail = 228;
    constexpr float kHeader = 66;
    constexpr float kBodyPad = 26;
    constexpr float kMaxContentWidth = 1040;

    void empty(Box& n) {
      while (n.children().size() > 1) {
        n.removeChild(n.children().back().get());
      }
    }
    std::unique_ptr<Button>
    navButton(std::string_view title, std::string_view glyph, bool active, std::function<void()> callback) {
      auto b = button(title, glyph, std::move(callback), ButtonVariant::Ghost, 40);
      b->setContentAlign(ButtonContentAlign::Start);
      b->setPadding(7, 11);
      b->setGlyphSize(18);
      b->setSelected(active);
      return b;
    }

  } // namespace

  SettingsWindow::SettingsWindow(
      WaylandConnection& wayland, RenderContext& render, TextInputService& textInput,
      std::function<void(bool, std::string_view)> theme
  )
      : m_wayland(wayland), m_render(render), m_textInput(textInput), m_theme(std::move(theme)), m_model(readProfile()),
        m_surface(wayland), m_dropdown(wayland, render) {
    std::vector<Monitor> monitors;
    for (const auto& output : wayland.outputs()) {
      if (output.connectorName.empty()) {
        continue;
      }
      Monitor monitor{.name = output.connectorName, .width = output.logicalWidth, .height = output.logicalHeight};
      if (output.logicalWidth > 0 && output.logicalHeight > 0) {
        monitor.position = {output.logicalX, output.logicalY};
      }
      const auto& transforms = setting("output.transform").choices;
      const auto transform = static_cast<std::size_t>(output.effectiveTransform());
      if (transform < transforms.size()) {
        monitor.defaults["output.transform"] = transforms[transform];
      }
      if (output.width > 0 && output.height > 0) {
        monitor.defaults["output.mode"] = std::format("{} × {}", output.width, output.height);
      }
      monitor.defaults["output.scale"] = std::format("{:g}%", output.configuredScale() * 100);
      monitors.push_back(std::move(monitor));
    }
    m_model.setMonitors(std::move(monitors));
    syncUmbriel(UmbrielOperation::Load);
    // Match the compositor's negotiated decoration mode, not a guessed desktop
    // environment name. Umbriel only advertises the manager in prefer_no_csd mode.
    m_surface.setRoleLifecycleCallbacks(
        [this](xdg_toplevel* role) {
          if (auto* manager = m_wayland.extension<DecorationManager>().manager()) {
            m_decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(manager, role);
            static const zxdg_toplevel_decoration_v1_listener listener{
                .configure = [](void* data, zxdg_toplevel_decoration_v1*, std::uint32_t mode) {
                  auto& self = *static_cast<SettingsWindow*>(data);
                  self.m_serverDecorated = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
                  self.m_chromeDirty = true;
                  self.m_surface.requestLayout();
                }
            };
            zxdg_toplevel_decoration_v1_add_listener(m_decoration, &listener, this);
            zxdg_toplevel_decoration_v1_set_mode(m_decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
          }
        },
        [this] {
          stopShortcutRecording();
          if (m_decoration) {
            zxdg_toplevel_decoration_v1_destroy(m_decoration);
          }
          m_decoration = nullptr;
        }
    );
    m_widgetDrag.setDropCallback(
        [this](const std::string& callback, const std::string& payload, const std::string& target) {
          if (callback != "move-widget") {
            return;
          }
          auto position = [](std::string_view raw) -> std::pair<std::string, std::size_t> {
            const auto delimiter = raw.find('|');
            if (delimiter == std::string_view::npos) {
              return {};
            }
            return {
                std::string(raw.substr(0, delimiter)),
                static_cast<std::size_t>(std::stoul(std::string(raw.substr(delimiter + 1))))
            };
          };
          const auto [source, from] = position(payload);
          const auto [destination, to] = position(target);
          if (m_model.moveWidget(source, from, destination, to)) {
            requestBody(true);
          }
        }
    );
    m_surface.setRenderContext(&m_render);
    m_surface.setAnimationManager(&m_animations);
    m_surface.setOpaque(true);
    m_surface.setDebugName("pollen-settings");
    m_surface.setConfigureCallback([this](auto, auto) { m_surface.requestLayout(); });
    m_surface.setScaleChangedCallback([this](auto) { m_surface.requestLayout(); });
    m_surface.setPrepareFrameCallback([this](bool u, bool l) { prepare(u, l); });
    m_dispatcher.setCursorShapeCallback([this](auto serial, auto shape) { m_wayland.setCursorShape(serial, shape); });
    m_dispatcher.setFocusChangeCallback([this](InputArea*, InputArea* focused) {
      if (m_recordingSession && !recordingChord()) {
        stopShortcutRecording();
      }
      if (focused && InputDispatcher::keyboardModality()) {
        if (auto* scroll = findEnclosingScrollView(focused)) {
          scroll->requestScrollIntoView(focused);
          m_surface.requestLayout();
        }
      }
    });
    m_wayland.setPointerEventCallback([this](const auto& e) { pointer(e); });
    m_wayland.setKeyboardEventCallback([this](const auto& e) { keyboard(e); });
    m_wayland.setKeyboardFocusCallback([this](wl_surface* surface, bool entered) {
      if (surface != m_surface.wlSurface()) {
        return;
      }
      if (entered) {
        syncShortcutRecording();
      } else {
        if (recordingChord()) {
          m_dispatcher.setFocus(nullptr);
        }
        stopShortcutRecording();
        if (!m_dropdown.isSelectDropdownOpen()) {
          m_dispatcher.cancelPointerCapture();
        }
      }
    });
    m_wayland.setKeyboardModifiersCallback([this](std::uint32_t) {
      if (m_finishingChord) {
        finishShortcutRecording();
      }
    });
  }

  SettingsWindow::~SettingsWindow() {
    stopShortcutRecording();
    m_wayland.setKeyboardModifiersCallback({});
    m_wayland.setKeyboardFocusCallback({});
    m_wayland.setKeyboardEventCallback({});
    m_wayland.setPointerEventCallback({});
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocusChangeCallback({});
    m_dispatcher.setSceneRoot(nullptr);
    m_dispatcher.setTextInputContext(nullptr, nullptr);
    m_surface.setSceneRoot(nullptr);
    m_root.reset();
  }

  bool SettingsWindow::open(std::uint32_t width, std::uint32_t height, Location initial) {
    m_location = std::move(initial);
    m_history = {m_location};
    if (!m_surface.initialize(
            nullptr,
            {.width = width,
             .height = height,
             .minWidth = 800,
             .minHeight = 530,
             .title = i18n::tr("settings.window.title"),
             .appId = settingsAppId}
        )) {
      return false;
    }
    m_dispatcher.setTextInputContext(m_surface.wlSurface(), &m_textInput);
    return true;
  }

  void SettingsWindow::pointer(const PointerEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      if (m_dropdown.onPointerEvent(e)) {
        return;
      }
      if (e.type == PointerEvent::Type::Button && e.pressed) {
        m_dropdown.closeSelectDropdown();
        return;
      }
    }
    if (e.surface != m_surface.wlSurface()) {
      return;
    }
    const auto x = static_cast<float>(e.sx), y = static_cast<float>(e.sy);
    switch (e.type) {
    case PointerEvent::Type::Enter:
      m_dispatcher.pointerEnter(x, y, e.serial);
      break;
    case PointerEvent::Type::Leave:
      m_dispatcher.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_dispatcher.pointerMotion(x, y, e.serial);
      break;
    case PointerEvent::Type::Button:
      if (e.pressed && m_finishingChord) {
        stopShortcutRecording();
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      m_dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
    syncShortcutRecording();
  }

  bool SettingsWindow::recordingChord() const {
    const auto* focus = m_dispatcher.focusedArea();
    return focus && focus->capturesAllKeys();
  }

  void SettingsWindow::syncShortcutRecording() {
    // Only the active chord recorder captures all keys. Leave text fields uninhibited.
    if (m_finishingChord
        || !recordingChord()
        || m_recordingSession
        || m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    m_recordingSession = true;
    m_shortcutsInhibitor =
        m_wayland.extension<ShortcutInhibitManager>().inhibit(m_surface.wlSurface(), m_wayland.seat());
    if (!m_shortcutsInhibitor) {
      feedback(i18n::tr("settings.bindings.reserved"), Notice::Warning);
      return;
    }
    static const zwp_keyboard_shortcuts_inhibitor_v1_listener listener{
        .active =
            [](void* data, zwp_keyboard_shortcuts_inhibitor_v1*) {
              auto& self = *static_cast<SettingsWindow*>(data);
              if (!self.m_finishingChord) {
                self.m_shortcutTimer.stop();
              }
            },
        .inactive =
            [](void* data, zwp_keyboard_shortcuts_inhibitor_v1*) {
              static_cast<SettingsWindow*>(data)->shortcutInhibitionUnavailable();
            }
    };
    zwp_keyboard_shortcuts_inhibitor_v1_add_listener(m_shortcutsInhibitor, &listener, this);
    // Some compositors can decline the request (e.g. via a window rule)
    // without an initial inactive event. Don't wait indefinitely.
    m_shortcutTimer.start(std::chrono::seconds(1), [this] { shortcutInhibitionUnavailable(); });
  }

  void SettingsWindow::stopShortcutRecording() {
    m_shortcutTimer.stop();
    if (m_shortcutsInhibitor) {
      zwp_keyboard_shortcuts_inhibitor_v1_destroy(m_shortcutsInhibitor);
      m_shortcutsInhibitor = nullptr;
    }
    m_recordingSession = false;
    m_finishingChord = false;
    m_recordedKeys.clear();
  }

  void SettingsWindow::finishShortcutRecording() {
    // The recorder commits on key-down. Keep the inhibitor until key-up and
    // modifier release, so a Super tap or release binding cannot fire.
    if (!m_shortcutsInhibitor || (m_recordedKeys.empty() && m_wayland.keyboardModifiers() == 0)) {
      stopShortcutRecording();
    } else if (!m_finishingChord) {
      m_finishingChord = true;
      m_wayland.stopKeyRepeat();
      // Bound the release wait if a keyboard is disconnected mid-chord.
      m_shortcutTimer.start(std::chrono::seconds(3), [this] { stopShortcutRecording(); });
    }
  }

  void SettingsWindow::shortcutInhibitionUnavailable() {
    if (recordingChord()) {
      m_dispatcher.setFocus(nullptr);
      feedback(i18n::tr("settings.bindings.capture-unavailable"), Notice::Error);
    }
    stopShortcutRecording();
  }

  void SettingsWindow::keyboard(const KeyboardEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_finishingChord) {
      if (!e.pressed) {
        m_recordedKeys.erase(e.key);
        finishShortcutRecording();
      }
      return;
    }
    const bool wasRecording = recordingChord();
    if (pickerOpen() && e.pressed && !wasRecording) {
      if ((browsingActions() || m_rulePicker)
          && (KeySymbol::isEscape(e.sym) || ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)))) {
        if (m_rulePicker) {
          returnToRule();
        } else {
          returnToBinding();
        }
        return;
      }
      if (KeySymbol::isEscape(e.sym)) {
        closePicker();
        return;
      }
      if ((browsingActions() || m_rulePicker)
          && m_pickerSearch
          && m_pickerResults
          && e.modifiers == 0
          && (KeySymbol::isDown(e.sym) || KeySymbol::isUp(e.sym))) {
        auto* focus = m_dispatcher.focusedArea();
        if (focus == m_pickerSearch->inputArea() || findEnclosingScrollView(focus) == m_pickerResults) {
          m_dispatcher.cycleTabFocusInSubtree(m_pickerResults->content(), KeySymbol::isUp(e.sym));
          return;
        }
      }
      if (KeySymbol::isTab(e.sym)) {
        if (m_pickerOverlay) {
          m_dispatcher.cycleTabFocusInSubtree(
              m_pickerOverlay, (e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab
          );
        }
        return;
      }
      if ((e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l) && m_pickerSearch) {
        m_dispatcher.setFocus(m_pickerSearch->inputArea());
        m_pickerSearch->selectAll();
        return;
      }
      if (m_files && (e.modifiers & KeyMod::Alt) && KeySymbol::isUp(e.sym)) {
        browseTo(m_files->directory.parent_path());
        return;
      }
      if (m_model.ruleDraft && !m_rulePicker && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        saveRule();
        return;
      }
      if (editingBinding() && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        saveBinding();
        return;
      }
    }
    if (wasRecording) {
      if (e.repeat) {
        return;
      }
      if (e.pressed) {
        m_recordedKeys.insert(e.key);
      } else {
        m_recordedKeys.erase(e.key);
      }
    }
    if (e.pressed && !wasRecording && !pickerOpen()) {
      if ((e.modifiers & KeyMod::Ctrl) && (e.sym == XKB_KEY_f || e.sym == XKB_KEY_l)) {
        if (m_search) {
          m_dispatcher.setFocus(m_search->inputArea());
          m_search->selectAll();
        }
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)) {
        back();
        return;
      }
      if ((e.modifiers & KeyMod::Alt) && KeySymbol::isRight(e.sym)) {
        forward();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && !m_query.empty()) {
        clearSearch();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && !m_appPicker.empty()) {
        cancelAppPicker();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && !m_widgetEditor.empty()) {
        closeWidgetEditor();
        return;
      }
      if (KeySymbol::isTab(e.sym)) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab);
        return;
      }
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
    if (wasRecording && !recordingChord()) {
      finishShortcutRecording();
    } else {
      syncShortcutRecording();
      if (!wasRecording && recordingChord() && e.pressed) {
        m_recordedKeys.insert(e.key);
      }
    }
  }

  void SettingsWindow::prepare(bool, bool needsLayout) {
    if (!m_surface.width() || !m_surface.height()) {
      return;
    }
    auto& renderer = m_surface.renderTarget().renderer();
    if (!m_render.makeCurrent(m_surface.renderTarget())) {
      return;
    }
    const bool resized = m_width != m_surface.width() || m_height != m_surface.height();
    if (resized || m_chromeDirty || !m_root) {
      const bool keepFocus = m_restoreFocus || resized;
      auto focus = keepFocus ? m_dispatcher.captureTabFocus() : InputDispatcher::TabFocusSnapshot{};
      if (resized && m_scroll && !m_bodyDirty) {
        m_restoreScroll = m_scroll->scrollOffset();
      }
      m_width = m_surface.width();
      m_height = m_surface.height();
      rebuildChrome();
      rebuildBody();
      updateActions();
      m_root->layout(renderer);
      if (keepFocus) {
        m_dispatcher.restoreTabFocus(std::move(focus));
      }
      m_restoreFocus = false;
    } else {
      if (m_bodyDirty) {
        auto focus = m_restoreFocus ? m_dispatcher.captureTabFocus() : InputDispatcher::TabFocusSnapshot{};
        rebuildBody();
        m_root->layout(renderer);
        if (m_restoreFocus) {
          m_dispatcher.restoreTabFocus(std::move(focus));
        }
        m_restoreFocus = false;
      }
      if (m_previewDirty) {
        updatePreview();
      }
      if (m_actionsDirty) {
        updateActions();
      }
      if (needsLayout || m_root->layoutDirty()) {
        m_root->layout(renderer);
      }
    }
    if (m_pickerDirty) {
      buildPicker(renderer);
    } else if (m_pickerResultsDirty && (browsingActions() || m_rulePicker)) {
      refreshOptionResults();
    } else if (m_pickerResultsDirty) {
      refreshWidgetPickerResults();
    }
    if (m_root->layoutDirty()) {
      m_root->layout(renderer);
    }
    if (m_pickerSearch && m_dispatcher.focusedArea() == nullptr) {
      m_dispatcher.setFocus(m_pickerSearch->inputArea());
    }
    m_dispatcher.syncPointerHover();
  }

  void SettingsWindow::requestBody(bool keepScroll) {
    m_restoreScroll = keepScroll && m_scroll ? m_scroll->scrollOffset() : 0;
    m_restoreFocus = keepScroll;
    m_bodyDirty = true;
    m_surface.requestLayout();
  }

  std::string SettingsWindow::umbrielErrorText(UmbrielOperation operation) const {
    if (operation == UmbrielOperation::Load) {
      return i18n::tr("settings.window.load-failed");
    }
    // Only show translated validation messages. Keep raw IPC errors in the log.
    if (auto result = m_model.registry.validate(m_model.bindings, m_model.collections); !result) {
      return result.error();
    }
    return i18n::tr("settings.window.save-failed");
  }

  bool SettingsWindow::syncUmbriel(UmbrielOperation operation) {
    if (operation == UmbrielOperation::Save && !m_umbriel.writable()) {
      return false;
    }
    const auto result = operation == UmbrielOperation::Load ? m_umbriel.load(m_model) : m_umbriel.save(m_model);
    if (!result) {
      logError("Umbriel settings: {}", result.error());
      if (operation == UmbrielOperation::Save && m_umbrielFailure != operation) {
        clearFeedback();
        // Keep the recovery actions visible in the window, including when there is no notification service.
        m_notifications.send(Notice::Error, i18n::tr("settings.window.title"), umbrielErrorText(operation), {});
      }
      m_umbrielFailure = operation;
      if (m_body) {
        requestBody(true);
      }
      return false;
    }
    if (m_umbrielFailure) {
      m_umbrielFailure.reset();
      requestBody(true);
    }
    return true;
  }

  void SettingsWindow::commitSetting(const Setting& field) {
    if (m_model.editingRule(field)) {
      return;
    }
    if (field.usesUmbriel() && field.page != "displays") {
      syncUmbriel(UmbrielOperation::Save);
      if (m_model.collections.contains(field.page)) {
        requestBody(true);
      }
    }
  }

  void SettingsWindow::addUmbrielError(float left, float top) {
    const auto operation = *m_umbrielFailure;
    const bool saving = operation == UmbrielOperation::Save;
    auto panel = row(10);
    panel->setSize(m_contentWidth, 74);
    panel->setPadding(8, 12);
    panel->setRadius(10);
    panel->setFill(colorSpecFromRole(ColorRole::ErrorContainer));
    panel->addChild(icon("alert-circle", 20, ColorRole::OnErrorContainer));
    auto message = text(umbrielErrorText(operation), 13, ColorRole::OnErrorContainer, FontWeight::Medium, 3);
    message->setFlexGrow(1);
    panel->addChild(std::move(message));
    if (saving) {
      panel->addChild(button(
          i18n::tr("settings.window.discard"), "", [this] { syncUmbriel(UmbrielOperation::Load); },
          ButtonVariant::Outline, 34
      ));
    }
    panel->addChild(button(
        i18n::tr("settings.window.retry"), "refresh", [this, operation] { syncUmbriel(operation); },
        ButtonVariant::Primary, 34
    ));
    place(*m_body, std::move(panel), left, top);
  }
  void SettingsWindow::clearFeedback() {
    m_notifications.clearFallback();
    m_toastTimer.stop();
    m_message.clear();
    m_actionsDirty = true;
  }

  void SettingsWindow::feedback(const std::string& msg, Notice kind) {
    if (!msg.empty()) {
      clearFeedback();
      const auto title = m_location.page.empty() ? i18n::tr("settings.window.title") : page(m_location.page).title();
      m_notifications.send(kind, title, msg, [this, msg, kind] {
        m_notice = kind;
        m_message = msg;
        m_toastTimer.start(std::chrono::milliseconds(3200), [this] {
          m_message.clear();
          m_actionsDirty = true;
          m_surface.requestLayout();
        });
        m_actionsDirty = true;
        m_surface.requestLayout();
      });
    }
    m_actionsDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::navigate(Location loc, std::string highlight) {
    m_appPicker.clear();
    m_appCandidate.clear();
    m_widgetEditor.clear();
    m_listPicker.clear();
    m_addBar = false;
    m_renameBar = false;
    m_confirmRemoveBar = false;
    m_addMonitor = false;
    if (!m_query.empty()) {
      m_query.clear();
      if (m_search) {
        m_search->setValue("");
      }
    }
    m_highlight = std::move(highlight);
    if (loc != m_location) {
      m_history.resize(m_historyIndex + 1);
      m_history.push_back(loc);
      m_historyIndex = m_history.size() - 1;
    }
    m_location = std::move(loc);
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::back() {
    if (!m_appPicker.empty()) {
      cancelAppPicker();
      return;
    }
    if (!m_widgetEditor.empty()) {
      closeWidgetEditor();
      return;
    }
    if (!m_query.empty()) {
      clearSearch();
      return;
    }
    if (m_historyIndex == 0) {
      return;
    }
    m_location = m_history[--m_historyIndex];
    m_highlight.clear();
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::forward() {
    m_appPicker.clear();
    m_appCandidate.clear();
    if (m_historyIndex + 1 >= m_history.size()) {
      return;
    }
    m_query.clear();
    m_location = m_history[++m_historyIndex];
    m_highlight.clear();
    clearFeedback();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::clearSearch() {
    m_query.clear();
    if (m_search) {
      m_search->setValue("");
    }
    m_highlight.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::changeQuery(std::string q) {
    m_searchBatches = 1;
    m_query = std::move(q);
    m_appPicker.clear();
    m_appCandidate.clear();
    m_highlight.clear();
    clearFeedback();
    requestBody();
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildChrome() {
    stopShortcutRecording();
    m_widgetDrag.cancel();
    m_widgetDrag.setOverlayRoot(nullptr);
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setSceneRoot(nullptr);
    m_surface.setSceneRoot(nullptr);
    m_scroll = nullptr;
    m_toast = nullptr;
    m_resetButton = nullptr;
    m_countdown = nullptr;
    m_search = nullptr;
    m_pickerOverlay = nullptr;
    m_pickerSearch = nullptr;
    m_pickerResults = nullptr;
    m_pickerDirty = pickerOpen();
    const auto w = static_cast<float>(m_width), h = static_cast<float>(m_height);
    const float rail = w < 900 ? 192 : kRail;
    m_root = box(ColorRole::Surface, w, h);
    m_widgetDrag.setOverlayRoot(m_root.get());
    m_root->setAnimationManager(&m_animations);
    m_root->setPopupContext(&m_dropdown);
    m_dropdown.setParent(
        m_surface.xdgSurface(), m_surface.wlSurface(), m_wayland.outputForSurface(m_surface.wlSurface())
    );
    auto header = box(ColorRole::Surface, w, kHeader);
    auto logo = ui::image({.width = 34, .height = 34});
    logo->setSourceFile(m_surface.renderTarget().renderer(), paths::assetPath("pollen-mark.svg").string());
    place(*header, std::move(logo), 18, 16);
    place(*header, text(i18n::tr("settings.window.title"), 21, ColorRole::OnSurface, FontWeight::SemiBold), 60, 19);
    auto arrows = row(4);
    auto prev = button("", "chevron-left", [this] { back(); });
    m_backButton = prev.get();
    auto next = button("", "chevron-right", [this] { forward(); });
    next->setEnabled(m_historyIndex + 1 < m_history.size());
    prev->setTooltip(i18n::tr("settings.window.back"));
    next->setTooltip(i18n::tr("settings.window.forward"));
    prev->setSize(36, 38);
    next->setSize(36, 38);
    arrows->addChild(std::move(prev));
    arrows->addChild(std::move(next));
    place(*header, std::move(arrows), rail + 10, 14);

    const float searchX = rail + 104;
    const float modeX = w - (m_serverDecorated ? 54 : 165);
    const float searchW = std::min(460.F, modeX - searchX - 18);
    auto searchFrame = box(ColorRole::SurfaceContainerLow, searchW, 40, 8);
    searchFrame->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), 1);
    place(*searchFrame, icon("search", 17, ColorRole::OnSurfaceVariant), 12, 12);
    auto input = std::make_unique<Input>();
    input->setValue(m_query);
    input->setPlaceholder(i18n::tr("settings.window.search-placeholder"));
    input->setFrameVisible(false);
    input->setClearButtonEnabled(true);
    input->setFontSize(14);
    input->setControlHeight(38);
    input->setSize(searchW - 42, 38);
    input->setSubmitOnEnter(true);
    input->setOnSubmit([this](const std::string& value) {
      const auto hits = search(value, m_model.bindings.items(), m_umbriel.writable());
      if (!hits.empty()) {
        const auto& p = page(hits.front().pageId);
        m_bindingFilter = hits.front().bindingQuery;
        m_bindingGroup = "All";
        navigate({p.domain, p.id}, hits.front().settingId);
      }
    });
    input->inputArea()->setTabFocusKey("search");
    m_search = place(*searchFrame, std::move(input), 35, 1);
    Box* shortcut = nullptr;
    if (searchW >= 315) {
      auto hint = ui::box({.styleRadius = 5, .width = 51, .height = 22});
      hint->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), 1);
      place(*hint, text("Ctrl + F", 11, ColorRole::OnSurfaceVariant), 6, 4);
      hint->setHitTestVisible(false);
      hint->setVisible(m_query.empty());
      shortcut = place(*searchFrame, std::move(hint), searchW - 61, 9);
    }
    m_search->setOnChange([this, shortcut](const std::string& value) {
      if (shortcut) {
        shortcut->setVisible(value.empty());
      }
      changeQuery(value);
    });
    place(*header, std::move(searchFrame), searchX, 13);
    const bool light = isResolvedLightTheme();
    auto mode = button(
        "", light ? "moon" : "sun",
        [this, light] { change(setting("theme.mode"), std::string(light ? "Dark" : "Light")); }, ButtonVariant::Outline,
        36
    );
    mode->setTooltip(light ? i18n::tr("settings.window.dark-mode") : i18n::tr("settings.window.light-mode"));
    place(*header, std::move(mode), modeX, 15);

    if (!m_serverDecorated) {
      auto minimize = button("", "minus", [this] { m_surface.minimize(); });
      auto maximize = button("", "square", [this] { m_surface.toggleMaximized(); });
      auto close = button("", "x", [this] { m_surface.close(); });
      minimize->setTooltip(i18n::tr("settings.window.minimize"));
      maximize->setTooltip(i18n::tr("settings.window.maximize"));
      close->setTooltip(i18n::tr("common.close"));
      for (auto* b : {minimize.get(), maximize.get(), close.get()}) {
        b->setControlHeight(32);
        b->setSize(32, 32);
      }
      place(*header, std::move(minimize), w - 116, 17);
      place(*header, std::move(maximize), w - 80, 17);
      place(*header, std::move(close), w - 44, 17);
      // A free area of the header doubles as the client-side title bar.
      auto drag = std::make_unique<InputArea>();
      drag->setSize(rail, kHeader);
      drag->setOnPress([this](const InputArea::PointerData& press) {
        if (press.pressed && press.button == BTN_LEFT) {
          m_surface.beginMove(press.serial);
        }
      });
      place(*header, std::move(drag), 0, 0);
    }
    place(*m_root, std::move(header), 0, 0);
    place(*m_root, dividerLine(w), 0, kHeader);

    auto railBox = box(ColorRole::Surface, rail, h - kHeader - 1);
    addAccount(*railBox, rail);
    auto nav = column(4);
    nav->setSize(rail - 24, 0);
    for (const auto& d : domains()) {
      auto b =
          navButton(d.title(), d.icon, d.id == m_location.domain && m_location.page != "profile", [this, id = d.id] {
            navigate({id, {}});
          });
      if (rail < 200) {
        b->setFontSize(13);
      }
      nav->addChild(std::move(b));
    }
    place(*railBox, std::move(nav), 12, 15);

    place(*m_root, std::move(railBox), 0, kHeader + 1);
    place(*m_root, dividerLine(1, h - kHeader - 1), rail, kHeader + 1);

    m_bodyWidth = w - rail - 1;
    m_bodyHeight = h - kHeader - 1;
    m_body = place(*m_root, box(ColorRole::Surface, m_bodyWidth, m_bodyHeight), rail + 1, kHeader + 1);

    m_surface.setSceneRoot(m_root.get());
    m_dispatcher.setSceneRoot(m_root.get());
    m_chromeDirty = false;
    m_bodyDirty = true;
    m_actionsDirty = true;
  }

  void SettingsWindow::rebuildBody() {
    if (!m_finishingChord) {
      stopShortcutRecording();
    }
    m_widgetDrag.cancel();
    m_dropdown.closeSelectDropdown();
    m_profileName = nullptr;
    m_profileAvatar = nullptr;
    m_initialsAvatar = nullptr;
    m_highlightNode = nullptr;
    m_layoutPreviews.clear();
    m_resetButton = nullptr;
    m_countdown = nullptr;
    m_scroll = nullptr;
    empty(*m_body);
    const float available = m_bodyWidth - 2 * kBodyPad - 10;
    m_contentWidth = std::min(available, kMaxContentWidth);
    const float inset = (available - m_contentWidth) / 2;
    const float left = kBodyPad + inset;
    float scrollTop = 22;
    if (!m_query.empty() || !m_location.page.empty()) {
      auto crumb = row(5);
      crumb->setSize(m_contentWidth + 10, 0);
      if (!m_query.empty()) {
        crumb->addChild(icon("search", 16, ColorRole::OnSurfaceVariant));
        crumb->addChild(text(i18n::tr("settings.window.search"), 13, ColorRole::OnSurfaceVariant));
        crumb->addChild(ui::spacer());
        crumb->addChild(
            button(i18n::tr("settings.window.clear-search"), "x", [this] { clearSearch(); }, ButtonVariant::Ghost, 30)
        );
      } else {
        const auto& category = domain(m_location.domain);
        crumb->addChild(button(
            category.title(), category.icon, [this] { navigate({m_location.domain, {}}); }, ButtonVariant::Ghost, 30
        ));
        crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
        if (!m_appPicker.empty()) {
          crumb->addChild(
              button(page("apps").title(), page("apps").icon, [this] { cancelAppPicker(); }, ButtonVariant::Ghost, 30)
          );
          crumb->addChild(icon("chevron-right", 14, ColorRole::OnSurfaceVariant));
          crumb->addChild(text(i18n::tr("settings.window.choose-app"), 13, ColorRole::OnSurfaceVariant));
        } else {
          crumb->addChild(text(page(m_location.page).title(), 13, ColorRole::Primary));
        }
      }
      place(*m_body, std::move(crumb), left, 9);
      scrollTop = 52;
    }
    if (m_umbrielFailure == UmbrielOperation::Save
        || (m_umbrielFailure == UmbrielOperation::Load
            && m_query.empty()
            && !m_location.page.empty()
            && page(m_location.page).umbrielFields() != UmbrielFields::None)) {
      addUmbrielError(left, scrollTop);
      scrollTop += 86;
    }
    if (m_model.displayDirty() || m_model.displayPreviewing()) {
      auto actions = column(0);
      actions->setSize(m_contentWidth, 0);
      addDisplayActions(*actions);
      place(*m_body, std::move(actions), left, scrollTop - 6);
      scrollTop += 112;
    }
    auto scroll = std::make_unique<ScrollView>();
    scroll->setScrollbarVisible(true);
    scroll->setReserveScrollbarGutter(true);
    scroll->setSize(m_bodyWidth - 2 * kBodyPad + 10, m_bodyHeight - scrollTop - 4);
    scroll->content()->setAlign(FlexAlign::Stretch);
    scroll->content()->setGap(18);
    m_scroll = place(*m_body, std::move(scroll), kBodyPad, scrollTop);
    auto& content = *m_scroll->content();
    content.setPadding(4, 1 + inset, 26, 1 + inset);
    if (!m_query.empty()) {
      results(content);
    } else if (!m_appPicker.empty()) {
      appPicker(content);
    } else if (!m_widgetEditor.empty()) {
      widgetEditor(content);
    } else if (m_location.page.empty()) {
      domainHub(content);
    } else {
      detail(content);
    }
    if (m_highlightNode && m_restoreScroll == 0) {
      m_scroll->requestScrollIntoView(m_highlightNode);
    } else {
      m_scroll->requestScrollToOffset(m_restoreScroll);
    }
    m_restoreScroll = 0;
    m_bodyDirty = false;
    m_previewDirty = false;
    m_actionsDirty = true;
  }

  void SettingsWindow::updateActions() {
    m_backButton->setEnabled(m_historyIndex > 0 || !m_query.empty() || !m_appPicker.empty() || !m_widgetEditor.empty());
    if (m_resetButton) {
      m_resetButton->setEnabled(m_model.changedCount(m_location.page) > 0);
    }
    if (m_toast) {
      m_root->removeChild(m_toast);
      m_toast = nullptr;
    }
    if (!m_message.empty()) {
      const bool editing = editingBinding() || m_model.ruleDraft;
      const float w = std::min(450.F, editing ? static_cast<float>(m_width) - 80 : m_bodyWidth - 40);
      auto anchor = column();
      anchor->setSize(w, 100);
      anchor->setAlign(editing ? FlexAlign::Center : FlexAlign::End);
      anchor->setJustify(FlexJustify::End);
      anchor->setHitTestVisible(false);
      if (editing) {
        anchor->setZIndex(101);
      }
      auto toast = row(10);
      toast->setPadding(11, 15);
      toast->setStyleRadius(10);
      toast->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      toast->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
      switch (m_notice) {
      case Notice::Info:
        toast->addChild(icon("info-circle", 20));
        break;
      case Notice::Success:
        toast->addChild(icon("toast-notice", 20));
        break;
      case Notice::Warning:
        toast->addChild(icon("toast-warning", 20, ColorRole::Error));
        break;
      case Notice::Error:
        toast->addChild(icon("toast-error", 20, ColorRole::Error));
        break;
      }
      auto label = text(m_message, 14, ColorRole::OnSurface, FontWeight::Medium, 3);
      label->setMaxWidth(w - 60);
      toast->addChild(std::move(label));
      anchor->addChild(std::move(toast));
      const auto x = editing ? (static_cast<float>(m_width) - w) * .5F : static_cast<float>(m_width) - w - 22;
      const auto height = static_cast<float>(m_height);
      const auto bottom = editing && m_pickerResults ? (height + m_pickerResults->height()) * .5F - 12 : height - 22;
      m_toast = place(*m_root, std::move(anchor), x, bottom - 100);
    }
    m_actionsDirty = false;
  }

  void SettingsWindow::updatePreview() {
    if (m_profileName) {
      updateIdentity();
    }
    for (auto& [slot, mode] : m_layoutPreviews) {
      empty(*slot);
      slot->addChild(layoutPreview(m_model, mode, slot->width(), slot->height()));
    }
    m_previewDirty = false;
  }

} // namespace pollen
