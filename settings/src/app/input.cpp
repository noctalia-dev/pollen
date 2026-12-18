#include "ui/controls/input.h"

#include "app/settings_window.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "render/scene/input_area.h"
#include "ui/controls/box.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "wayland/wayland_connection.h"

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
      if (e.pressed && m_shortcutRecorder.finishing()) {
        m_shortcutRecorder.stop();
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
    m_shortcutRecorder.sync();
  }

  bool SettingsWindow::recordingChord() const {
    const auto* focus = m_dispatcher.focusedArea();
    return focus && focus->capturesAllKeys();
  }

  void SettingsWindow::keyboard(const KeyboardEvent& e) {
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_shortcutRecorder.finishing()) {
      if (!e.pressed) {
        m_shortcutRecorder.keyReleased(e.key);
        m_shortcutRecorder.finish();
      }
      return;
    }
    const bool wasRecording = recordingChord();
    if (pickerOpen() && e.pressed && !wasRecording) {
      if ((browsingActions() || activeRulePicker())
          && (KeySymbol::isEscape(e.sym) || ((e.modifiers & KeyMod::Alt) && KeySymbol::isLeft(e.sym)))) {
        if (activeRulePicker()) {
          m_rules.returnFromPicker();
        } else {
          m_bindings.returnFromPicker();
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
        m_rules.save();
        return;
      }
      if (editingBinding() && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        m_bindings.save();
        return;
      }
    }
    if (wasRecording) {
      if (e.repeat) {
        return;
      }
      if (e.pressed) {
        m_shortcutRecorder.keyPressed(e.key);
      } else {
        m_shortcutRecorder.keyReleased(e.key);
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
      m_shortcutRecorder.finish();
    } else {
      m_shortcutRecorder.sync();
      if (!wasRecording && recordingChord() && e.pressed) {
        m_shortcutRecorder.keyPressed(e.key);
      }
    }
  }
} // namespace pollen
