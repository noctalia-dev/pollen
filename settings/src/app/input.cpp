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
  void SettingsWindow::scheduleTooltip(InputArea* area) {
    m_tooltipTimer.stop();
    m_tooltipReady = false;
    if (m_tooltip) {
      m_surface.requestLayout();
    }
    if (area && area->hasTooltip()) {
      // The control may be rebuilt before the timer fires. Resolve it again during layout.
      m_tooltipTimer.start(std::chrono::milliseconds(500), [this] {
        m_tooltipReady = true;
        m_surface.requestLayout();
      });
    }
  }

  void SettingsWindow::updateTooltip(Renderer& renderer) {
    const auto* area = InputDispatcher::keyboardModality() ? m_dispatcher.focusedArea() : m_dispatcher.hoveredArea();
    if (!m_tooltipReady || !area || m_dispatcher.pointerCaptured() || m_dropdown.isSelectDropdownOpen()) {
      if (m_tooltip) {
        m_root->removeChild(m_tooltip);
        m_tooltip = nullptr;
      }
      return;
    }
    const float gap = Style::spaceSm;
    const auto width = static_cast<float>(m_width);
    const auto height = static_cast<float>(m_height);
    if (!m_tooltip) {
      const auto hint = area->tooltipContent();
      const auto* message = std::get_if<std::string>(&hint);
      if (!message || message->empty()) {
        return;
      }
      auto tip = parts::card(gap);
      tip->setHitTestVisible(false);
      tip->setZIndex(102);
      tip->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      tip->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
      auto label = parts::text(*message, Style::fontSizeCaption, ColorRole::OnSurface, FontWeight::Normal, 0);
      label->setMaxWidth(std::min(width - 4 * gap, Style::fontSizeCaption * 44));
      tip->addChild(std::move(label));
      tip->layout(renderer);
      m_tooltip = parts::place(*m_root, std::move(tip), 0, 0);
    }
    float x, y;
    Node::mapToScene(area, 0, 0, x, y);
    const float below = y + area->height() + gap;
    x += (area->width() - m_tooltip->width()) / 2;
    y = below + m_tooltip->height() + gap <= height ? below : y - m_tooltip->height() - gap;
    m_tooltip->setPosition(std::clamp(x, gap, std::max(gap, width - gap - m_tooltip->width())), std::max(gap, y));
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
      scheduleTooltip(nullptr);
      if (e.pressed && m_keybindCapture.finishing()) {
        m_keybindCapture.stop();
      }
      // Mice report their thumb buttons as either pair. An open dialog or a drag in progress stays put.
      if (const bool goBack = e.button == BTN_SIDE || e.button == BTN_BACK;
          (goBack || e.button == BTN_EXTRA || e.button == BTN_FORWARD) && !pickerOpen() && !m_colorEdit) {
        if (e.pressed && !m_dispatcher.pointerCaptured()) {
          goBack ? back() : forward();
        }
        return;
      }
      m_dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      scheduleTooltip(nullptr);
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
      scheduleTooltip(nullptr);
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
    if (m_colorEdit) {
      if (e.pressed && KeySymbol::isEscape(e.sym)) {
        closeColorPicker();
      } else if (e.pressed && KeySymbol::isTab(e.sym)) {
        if (m_colorOverlay) {
          m_dispatcher.cycleTabFocusInSubtree(
              m_colorOverlay, (e.modifiers & KeyMod::Shift) != 0 || e.sym == XKB_KEY_ISO_Left_Tab
          );
        }
      } else if (e.pressed && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        applyColor();
      } else {
        m_dispatcher.keyEvent(e.sym, e.utf32, e.modifiers, e.pressed, e.preedit);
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
          m_keybinds.returnFromPicker();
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
      if (m_model.ruleDraft && !activeRulePicker() && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        m_rules.save();
        return;
      }
      if (editingKeybind() && e.modifiers == KeyMod::Ctrl && KeySymbol::isEnter(e.sym)) {
        m_keybinds.save();
        return;
      }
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
