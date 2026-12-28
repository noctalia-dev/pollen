#include "app/page/page_pointer.h"

#include "app/page/batch_rename_controller.h"
#include "app/page/details_header_controller.h"
#include "app/page/dialog_dropdown.h"
#include "app/page/drag_drop_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/file_pane.h"
#include "app/page/location_bar_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/page_context.h"
#include "app/page/rename_controller.h"
#include "app/page/sidebar_controller.h"
#include "app/page/status_bar_controller.h"
#include "app/page/submenu_controller.h"
#include "app/page/text_menu_controller.h"
#include "app/page/view_controller.h"
#include "app/page/zoom_controller.h"
#include "browser/miller_columns.h"
#include "config/settings.h"
#include "core/input/key_modifiers.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/browser/places_sidebar.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <string>
#include <wayland-client-protocol.h>

namespace {
  bool pressed(const PointerEvent& event) { return event.type == PointerEvent::Type::Button && event.pressed; }

  void forward(InputDispatcher& input, const PointerEvent& event, float x, float y) {
    switch (event.type) {
    case PointerEvent::Type::Enter:
      input.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      input.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      input.pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      break;
    case PointerEvent::Type::Axis:
      input.pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
          event.axisGestureSerial
      );
      break;
    }
  }
} // namespace

bool PagePointer::popupOwns(const wl_surface* surface) const {
  return m_page.popups().owns(surface)
      || m_features.submenus.owns(surface)
      || m_features.dropdown.owns(surface)
      || m_features.textMenu.owns(surface);
}

bool PagePointer::suggestionsContain(float x, float y) const {
  return !m_page.overlay() && m_features.locationBar.completionsContain(x, y);
}

bool PagePointer::drawerContains(float x, float y) const {
  return !m_page.overlay() && m_features.sidebar.drawerContains(x, y);
}

bool PagePointer::popupPress(const PointerEvent& event) {
  auto& popup = m_page.popups();
  if (popup.surface() == nullptr || !pressed(event)) {
    return false;
  }
  const bool inside = m_features.submenus.owns(event.surface)
      || (popup.owns(event.surface)
          && event.sx >= 0
          && event.sy >= 0
          && event.sx < popup.surface()->width()
          && event.sy < popup.surface()->height());
  if (!inside) {
    m_page.dispatcher().cancelPointerCapture();
    popup.dispatcher().cancelPointerCapture();
    if (popup.dismissal() == PopupDismiss::OutsideClick) {
      popup.dismiss();
    }
    return true;
  }
  // A grabbing menu ends when its window is activated mid-click, so only dialogs ask for focus.
  if (popup.dismissal() != PopupDismiss::OutsideClick
      && m_connection.lastKeyboardSurface() != m_page.surface().wlSurface()
      && !popupOwns(m_connection.lastKeyboardSurface())) {
    const std::weak_ptr<int> lifetime = m_lifetime;
    m_connection.extension<luciole::DesktopIntegration>().requestActivation(
        event.surface, event.serial, {}, [this, lifetime](const std::string& token) {
          if (!lifetime.expired() && !token.empty()) {
            m_connection.extension<luciole::DesktopIntegration>().activate(token, m_page.surface().wlSurface());
          }
        }
    );
  }
  return false;
}

bool PagePointer::renameButton(const PointerEvent& event, float x, float y) {
  if (!event.pressed) {
    return std::erase(m_swallowedButtons, event.button) > 0;
  }
  auto& renamer = m_features.renamer;
  if (!renamer.editingFile()) {
    renamer.cancelPendingResume();
    return false;
  }
  if (!renamer.inlineContains(x, y)) {
    renamer.commitOrCancelInline();
    return false;
  }
  // A right press goes on to the text menu.
  const bool textMenu = event.button == BTN_RIGHT && !m_features.drags.dragging();
  if ((event.button == BTN_LEFT || textMenu) && !renamer.submittingFile()) {
    return false;
  }
  if (!std::ranges::contains(m_swallowedButtons, event.button)) {
    m_swallowedButtons.push_back(event.button);
  }
  return true;
}

void PagePointer::handle(const PointerEvent& event) {
  if (m_features.dropdown.pointer(event) || m_features.textMenu.pointer(event) || popupPress(event)) {
    return;
  }
  auto& popup = m_page.popups();
  auto& drags = m_features.drags;
  auto* input = event.surface == m_page.surface().wlSurface() ? &m_page.dispatcher()
      : popup.owns(event.surface)                             ? &popup.dispatcher()
      : m_features.submenus.owns(event.surface)               ? &m_features.submenus.dispatcher()
                                                              : nullptr;
  if (input == nullptr) {
    return;
  }
  const auto x = static_cast<float>(event.sx), y = static_cast<float>(event.sy);
  const bool moved = event.type == PointerEvent::Type::Motion || event.type == PointerEvent::Type::Enter;
  if (input == &popup.dispatcher()) {
    m_features.batchRename.pointer(x, y, moved);
  }
  const bool page = input == &m_page.dispatcher();
  if (page && event.type == PointerEvent::Type::Button && renameButton(event, x, y)) {
    return;
  }
  if (page && suggestionsContain(x, y) && !drags.dragging()) {
    overlayPointer(*input, event, x, y);
    return;
  }
  const bool middlePress = page && pressed(event) && event.button == BTN_MIDDLE;
  if (page && drawerContains(x, y) && !drags.dragging()) {
    if (middlePress) {
      (void)openInNewTab(x, y);
      if (m_features.sidebar.places().containsScenePoint(x, y)) {
        return;
      }
    }
    drags.trackButton(event);
    overlayPointer(*input, event, x, y);
    if (drags.dragging()) {
      drags.updateDrag();
    }
    return;
  }
  if (middlePress && openInNewTab(x, y)) {
    return;
  }
  if (page && m_page.overlay()) {
    drags.trackButton(event);
    overlayPointer(*input, event, x, y);
    return;
  }
  moveTo(x, y);
  if (page) {
    if (millerPointer(event, x, y)) {
      return;
    }
    drags.trackButton(event);
    m_features.locationBar.pointer(event, x, y);
  }
  if (pressed(event)) {
    popup.setSerial(event.serial);
    if (page) {
      m_features.keys.clearTypeahead();
      m_features.keys.setKeyboardFocus(false);
      m_page.requestSync();
    }
  }
  const bool rightPress = pressed(event) && event.button == BTN_RIGHT;
  // After the press bookkeeping above, so a field gets it too, and before the handlers below, which would take
  // the press from the inline rename editor.
  if (rightPress && !drags.dragging() && m_features.textMenu.press(*input, x, y, event)) {
    return;
  }
  if (page) {
    auto& header = m_features.header;
    if (header.release(event, x, y) || header.contextPress(event, x, y)) {
      return;
    }
    if (rightPress
        && m_features.statusBar.noticeShown()
        && m_features.pane.root().containsScenePoint(x, y)
        && !header.headerContains(x, y)) {
      m_features.menus.openFileMenu(std::nullopt, x, y);
      return;
    }
    if (drags.dragging() && event.type == PointerEvent::Type::Button && event.button == BTN_LEFT && !event.pressed) {
      drags.finishDrag();
      return;
    }
    if (m_features.locationBar.press(event, x, y)) {
      return;
    }
  }
  dispatch(*input, event, x, y);
  if (input == &m_features.submenus.dispatcher() && event.type != PointerEvent::Type::Leave) {
    m_features.submenus.pointer();
  }
  if (input == &popup.dispatcher() && moved) {
    m_features.submenus.menuHover();
  }
}

bool PagePointer::openInNewTab(float x, float y) {
  const auto open = [this](WorkspaceCommand command, const luciole::Location& location) {
    m_page.requestWorkspace(command, location, std::nullopt);
  };
  auto& sidebar = m_features.sidebar;
  if (drawerContains(x, y)) {
    if (sidebar.visible()) {
      if (const auto folder = sidebar.places().folderAt(x, y)) {
        open(WorkspaceCommand::OpenTab, folder->location);
      }
    }
    return true;
  }
  const auto command = (m_connection.keyboardModifiers() & KeyMod::Shift) != 0
      ? (m_page.settings().switchToNewTab ? WorkspaceCommand::NewBackgroundTab : WorkspaceCommand::NewTab)
      : WorkspaceCommand::OpenTab;
  if (const auto* list = m_page.fileList(); list && list->containsScenePoint(x, y)) {
    const auto& model = m_page.browser().model();
    if (const auto index = list->itemAtScene(x, y); index && *index < model.rows().size()) {
      const auto* entry = model.entry(model.rows()[*index]);
      if (entry && entry->isFolderLink()) {
        open(command, entry->navigationLocation());
      }
      return true;
    }
  }
  for (const auto& [location, button] : m_features.locationBar.breadcrumbs()) {
    if (button->containsScenePoint(x, y)) {
      open(command, location);
      return true;
    }
  }
  if (sidebar.hasPlaces()) {
    if (const auto folder = sidebar.places().folderAt(x, y)) {
      open(command, folder->location);
      return true;
    }
  }
  return false;
}

void PagePointer::overlayPointer(InputDispatcher& input, const PointerEvent& event, float x, float y) {
  moveTo(x, y);
  if (pressed(event)) {
    m_page.popups().setSerial(event.serial);
  }
  forward(input, event, x, y);
  m_page.surface().requestUpdate();
}

bool PagePointer::millerPointer(const PointerEvent& event, float x, float y) {
  if (!m_miller.enabled()) {
    return false;
  }
  if (pressed(event) && !m_features.renamer.inlineContains(x, y)) {
    if (const auto column = m_page.millerView().columnAt(x, y)) {
      m_page.focusMiller(*column, false);
      m_miller.interact(*column);
    }
  }
  if (event.type != PointerEvent::Type::Axis
      || !m_features.pane.root().containsScenePoint(x, y)
      || (event.axis != WL_POINTER_AXIS_HORIZONTAL_SCROLL && m_connection.keyboardModifiers() != KeyMod::Shift)) {
    return false;
  }
  InputArea::PointerData data;
  data.axisSource = event.axisSource;
  data.axisValue = event.axisValue;
  data.axisLines = event.axisLines;
  const float delta = data.scrollDelta(Style::scrollWheelStep);
  if (std::isfinite(delta)) {
    m_page.millerView().scrollBy(delta);
  }
  m_page.surface().requestLayout();
  return true;
}

void PagePointer::dispatch(InputDispatcher& input, const PointerEvent& event, float x, float y) {
  const bool page = &input == &m_page.dispatcher();
  if (event.type == PointerEvent::Type::Axis) {
    const auto modifiers = m_connection.keyboardModifiers();
    if (&input == &m_page.popups().dispatcher()) {
      m_features.submenus.menuScrolled();
    }
    if (page
        && m_page.view().mode() == luciole::ViewMode::List
        && m_features.pane.root().containsScenePoint(x, y)
        && (event.axis == WL_POINTER_AXIS_HORIZONTAL_SCROLL
            || (event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL && modifiers == KeyMod::Shift))) {
      m_features.header.scrollWheel(event);
      return;
    }
    if (page && m_features.zoom.scroll(event, modifiers)) {
      return;
    }
  }
  if (page && pressed(event)) {
    syncSearchOrder(true);
  }
  forward(input, event, x, y);
  if (!page) {
    return;
  }
  if (event.type == PointerEvent::Type::Leave) {
    m_features.drags.cancelLocalDrag();
  } else if (event.type == PointerEvent::Type::Motion) {
    syncSearchOrder(true);
    if (m_features.drags.dragging()) {
      m_features.drags.updateDrag();
    }
  }
}

void PagePointer::syncSearchOrder(bool pointerInput) {
  // A recursive search occupies the last column even if an ancestor has keyboard focus.
  auto& browser = m_page.locationBrowser();
  const auto& model = browser.model();
  if (!browser.searchRecursive() || browser.searchQuery().empty() || model.rows().empty()) {
    m_searchEntry.reset();
    return;
  }
  auto* list = m_page.fileList();
  const auto* view = m_miller.enabled() ? m_page.millerView().view(m_miller.columns().size() - 1) : list;
  // The dispatcher keeps the hover target during pointer capture. Tile tooltips and the
  // scrollbar have their own input areas inside the same view.
  const Node* hovered = m_page.dispatcher().hoveredArea();
  while (hovered && hovered != view) {
    hovered = hovered->parent();
  }
  // Layout can put new results under a stationary pointer, so only pointer input picks the entry.
  if (!hovered) {
    m_searchEntry.reset();
  } else if (pointerInput) {
    if (const auto row = view->itemAtScene(m_x, m_y); row && *row < model.rows().size()) {
      m_searchEntry = model.rows()[*row];
    }
  }
  // Every search run assigns new IDs, so a refreshed search sorts until the user interacts with it again.
  browser.setSearchOrderHeld(
      (m_searchEntry && model.rowOf(*m_searchEntry))
      || (view && view == list && m_features.keys.showsCursor() && model.selection().focused)
      || m_features.drags.dragging()
  );
}
