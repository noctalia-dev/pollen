#include "ui/controls/input.h"

#include "app/settings_window.h"
#include "core/input/key_modifiers.h"
#include "core/input/key_symbols.h"
#include "render/scene/input_area.h"
#include "ui/controls/box.h"
#include "ui/controls/scroll_view.h"
#include "ui/scroll_into_view.h"
#include "ui/ui_parts.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <linux/input-event-codes.h>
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
    if (e.surface != m_surface.wlSurface() || (m_model.displayPreviewing() && !m_dialogs.visible())) {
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
      m_tooltip.schedule(nullptr);
      if (e.pressed && m_keybindCapture.finishing()) {
        m_keybindCapture.stop();
      }
      // Mice report their thumb buttons as either pair. An open dialog or a drag in progress stays put.
      if (const bool goBack = e.button == BTN_SIDE || e.button == BTN_BACK;
          (goBack || e.button == BTN_EXTRA || e.button == BTN_FORWARD)
          && !m_dialogs.isOpen()
          && !m_colorDialog.isOpen()) {
        if (e.pressed && !m_dispatcher.pointerCaptured()) {
          goBack ? back() : forward();
        }
        return;
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      m_tooltip.schedule(nullptr);
      if (m_model.displayPreviewing()) {
        return;
      }
      m_dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
    m_keybindCapture.sync();
  }

  bool SettingsWindow::recordingChord() const {
    const auto* focus = m_dispatcher.focusedArea();
    return focus && focus->capturesAllKeys();
  }

  void SettingsWindow::keyboard(const KeyboardEvent& e) {
    if (e.pressed) {
      m_tooltip.schedule(nullptr);
    }
    if (m_dropdown.isSelectDropdownOpen()) {
      m_dropdown.onKeyboardEvent(e);
      return;
    }
    if (m_wayland.lastKeyboardSurface() != m_surface.wlSurface()) {
      return;
    }
    if (m_keybindCapture.finishing()) {
      if (!e.pressed) {
        m_keybindCapture.keyReleased(e.key);
        m_keybindCapture.finish();
      }
      return;
    }
    if (m_colorDialog.isOpen()) {
      if (!e.pressed || !m_colorDialog.keyPressed(e)) {
        m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
      }
      return;
    }
    const bool wasRecording = recordingChord();
    if (e.pressed && !wasRecording && m_dialogs.keyPressed(e)) {
      return;
    }
    if (wasRecording) {
      if (e.repeat) {
        return;
      }
      if (e.pressed) {
        m_keybindCapture.keyPressed(e.key);
      } else {
        m_keybindCapture.keyReleased(e.key);
      }
    }
    if (e.pressed && !wasRecording && !m_dialogs.isOpen()) {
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
      if (KeySymbol::isEscape(e.sym) && !m_navigation.query().empty()) {
        clearSearch();
        return;
      }
      if (KeySymbol::isEscape(e.sym) && m_appPicker) {
        cancelAppPicker();
        return;
      }
      if (KeySymbol::isTab(e.sym)) {
        m_dispatcher.cycleTabFocus((e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab);
        return;
      }
    }
    m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
    if (wasRecording && !recordingChord()) {
      m_keybindCapture.finish();
    } else {
      m_keybindCapture.sync();
      if (!wasRecording && recordingChord() && e.pressed) {
        m_keybindCapture.keyPressed(e.key);
      }
    }
  }
} // namespace pollen
