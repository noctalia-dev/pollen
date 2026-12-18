#include "ui/controls/input.h"

#include "app/settings_window.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "i18n/i18n.h"
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "platform/shortcut_inhibit.h"
#include "render/scene/input_area.h"
#include "ui/controls/box.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "wayland/wayland_connection.h"

#include <chrono>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace pollen {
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
    if (e.surface != m_surface.wlSurface() || (m_model.displayPreviewing() && !m_pickerOverlay)) {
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
      if (m_model.displayPreviewing()) {
        return;
      }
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
      if ((browsingActions() || activeRulePicker())
          && (KeySymbol::isEscape(e.sym) || ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)))) {
        if (activeRulePicker()) {
          returnToRule();
        } else {
          returnToBinding();
        }
        return;
      }
      if (KeySymbol::isEscape(e.sym)) {
        if (m_model.displayPreviewing()) {
          m_display.revert();
          return;
        }
        closePicker();
        return;
      }
      if ((browsingActions() || activeRulePicker())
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
      if (const auto* files = activeFiles(); files && (e.modifiers & KeyMod::Alt) && KeySymbol::isUp(e.sym)) {
        browseTo(files->directory.parent_path());
        return;
      }
      if (m_model.ruleDraft && !activeRulePicker() && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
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
      if (KeySymbol::isEscape(e.sym) && !m_widgets.editor.empty()) {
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
} // namespace pollen
