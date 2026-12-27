#include "app/page/page_keyboard.h"

#include "app/page/archive_controller.h"
#include "app/page/details_header_controller.h"
#include "app/page/dialog_dropdown.h"
#include "app/page/disk_usage_controller.h"
#include "app/page/drag_drop_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/file_pane.h"
#include "app/page/folder_icon_controller.h"
#include "app/page/location_bar_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/page_context.h"
#include "app/page/page_pointer.h"
#include "app/page/preview_controller.h"
#include "app/page/properties_controller.h"
#include "app/page/rename_controller.h"
#include "app/page/settings_controller.h"
#include "app/page/shortcuts_controller.h"
#include "app/page/sidebar_controller.h"
#include "app/page/text_menu_controller.h"
#include "app/page/trash_controller.h"
#include "app/page/zoom_controller.h"
#include "browser/miller_columns.h"
#include "config/keybinds.h"
#include "core/input/key_symbols.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_dispatcher.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/controls/input.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

namespace {
  bool matches(luciole::KeybindCommand command, const KeyboardEvent& event) {
    return luciole::keybindMatches(command, event.sym, event.modifiers);
  }
} // namespace

bool PageKeyboard::listFocused() const {
  auto* list = m_page.fileList();
  return list != nullptr && m_page.dispatcher().focusedArea() == list->focusArea();
}

void PageKeyboard::handle(const KeyboardEvent& event) {
  if (m_features.textMenu.key(event) || m_features.sidebar.key(event)) {
    return;
  }
  if (event.pressed) {
    m_page.popups().setSerial(m_connection.lastInputSerial());
    m_features.locationBar.keyPressed();
    if (cancelGesture(event)) {
      return;
    }
  }
  if (m_features.keys.escapeKey(event) || m_features.header.gestureActive()) {
    return;
  }
  if (m_features.drags.dragging()) {
    m_features.drags.updateDrag();
    return;
  }
  if (m_features.preview.selectionKey(event)) {
    return;
  }
  if (m_page.popups().surface() != nullptr) {
    popupKey(event);
    return;
  }
  // A new tab is active before its first frame builds the scene these handlers use.
  if (!m_features.pane.built()) {
    return;
  }
  if (m_features.archive.key(event) || m_features.diskUsage.key(event) || chooserKey(event)) {
    return;
  }
  if (event.pressed && event.preedit) {
    m_features.renamer.notePreeditKey();
  }
  if (event.pressed && !event.preedit && shortcutKey(event)) {
    return;
  }
  if (m_features.keys.typeKey(event)) {
    m_features.renamer.cancelPendingResume();
    return;
  }
  m_page.dispatcher().keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
}

void PageKeyboard::popupKey(const KeyboardEvent& event) {
  const bool taken = m_features.trash.key(event)
      || m_features.properties.resultsKey(event)
      || m_features.preview.quickPreviewKey(event)
      || m_features.dropdown.key(event)
      || m_features.folderIcon.escapeKey(event)
      || m_features.settings.key(event)
      || m_features.shortcuts.key(event);
  if (!taken) {
    m_features.menus.key(event);
  }
}

bool PageKeyboard::chooserKey(const KeyboardEvent& event) {
  if (!choosing() || !event.pressed || event.preedit) {
    return false;
  }
  if (matches(luciole::KeybindCommand::Cancel, event)) {
    if (!m_features.locationBar.escapeKey(event)) {
      m_chooser.cancel();
    }
    return true;
  }
  // Enter on a file list without a focused or selected item answers with the folder itself, as a chooser's
  // default button would; with an item, the list activates it.
  const auto& model = m_page.browser().model();
  if (event.modifiers == 0
      && KeySymbol::isEnter(event.sym)
      && listFocused()
      && !model.selection().focused
      && model.selectedIds().empty()) {
    m_chooser.open({});
    return true;
  }
  return false;
}

bool PageKeyboard::cancelGesture(const KeyboardEvent& event) {
  if (!matches(luciole::KeybindCommand::Cancel, event)) {
    return false;
  }
  if (m_features.header.gestureActive() || m_features.pane.resizing() || m_features.sidebar.resizing()) {
    m_page.dispatcher().cancelPointerCapture();
    return true;
  }
  if (m_features.drags.dragging()) {
    m_features.drags.cancelDrag();
    return true;
  }
  return false;
}

bool PageKeyboard::dispatchShortcut(const KeyboardEvent& event, std::initializer_list<Action> actions) {
  const auto action = luciole::shortcutAction(actions, event.sym, event.modifiers);
  if (action) {
    m_page.dispatchAction(*action);
  }
  return action.has_value();
}

bool PageKeyboard::administratorKey(const KeyboardEvent& event) {
  if (!matches(luciole::KeybindCommand::AdministratorAccess, event)) {
    return false;
  }
  if (!event.repeat && !choosing()) {
    const auto request = m_page.actionRequest(true);
    const auto action = request.folder && request.folder->isAdmin() ? Action::LeaveAdmin
        : request.targets.empty()                                   ? Action::OpenCurrentAdmin
                                                                    : Action::OpenAdmin;
    m_page.dispatchAction(action, request);
  }
  return true;
}

bool PageKeyboard::shortcutKey(const KeyboardEvent& event) {
  auto& keys = m_features.keys;
  auto& locationBar = m_features.locationBar;
  if (m_features.renamer.key(event)) {
    return true;
  }
  const bool editing = locationBar.textFocused() || m_features.renamer.editingFile();
  if (!editing && administratorKey(event)) {
    return true;
  }
  if (!editing && !event.repeat) {
    if (dispatchShortcut(
            event,
            {Action::Terminal, Action::CopyFiles, Action::CutFiles, Action::PasteFiles, Action::CopyTargetPath,
             Action::CopyTargetUri, Action::ContainingFolder, Action::ShowPreview, Action::Undo, Action::Redo}
        )) {
      return true;
    }
    if (listFocused() && dispatchShortcut(event, {Action::QuickPreview})) {
      return true;
    }
  }
  if (keys.preeditKey(event)
      || locationBar.menuKey(event)
      || locationBar.completionKey(event)
      || locationBar.filterKey(event)
      || windowKey(event)
      || locationBar.escapeKey(event)) {
    return true;
  }
  // Cancel elsewhere returns to the file list.
  if (!editing && matches(luciole::KeybindCommand::Cancel, event) && !listFocused()) {
    m_page.focusFileList();
    keys.focusEntered();
    m_page.requestSync();
    return true;
  }
  if (!editing && (navigationKey(event) || m_features.header.menuKey(event) || keys.commandKey(event))) {
    return true;
  }
  // View chords cannot be plain text keys, so they switch the view even while typing in a field.
  if (dispatchShortcut(event, {Action::Grid, Action::List, Action::Miller})) {
    return true;
  }
  if (!editing && dispatchShortcut(event, {Action::ShowHidden})) {
    return true;
  }
  if (listFocused() && (columnKey(event) || keys.listKey(event))) {
    m_features.renamer.cancelPendingResume();
    keys.setKeyboardFocus(true);
    m_features.pointer.syncSearchOrder();
    m_page.requestSync();
    return true;
  }
  return false;
}

bool PageKeyboard::windowKey(const KeyboardEvent& event) {
  auto& locationBar = m_features.locationBar;
  const bool focusPrevious = matches(luciole::KeybindCommand::FocusPrevious, event);
  if (focusPrevious || matches(luciole::KeybindCommand::FocusNext, event)) {
    (void)m_page.dispatcher().cycleTabFocus(focusPrevious);
    m_page.surface().requestRedraw();
    return true;
  }
  if (matches(luciole::KeybindCommand::Fullscreen, event) && !event.repeat) {
    m_page.surface().toggleFullscreen();
    return true;
  }
  if (dispatchShortcut(event, {Action::Settings, Action::KeyboardShortcuts})) {
    return true;
  }
  if (locationBar.hasLocationInput() && dispatchShortcut(event, {Action::EditLocation})) {
    return true;
  }
  if (luciole::shortcutMatches(Action::Search, event.sym, event.modifiers) && locationBar.hasFilterInput()) {
    if (m_page.dispatcher().focusedArea() != locationBar.filterInput().inputArea()) {
      m_page.dispatchAction(Action::Search);
    } else if (!event.repeat) {
      locationBar.toggleSearchScope();
    }
    return true;
  }
  return false;
}

bool PageKeyboard::navigationKey(const KeyboardEvent& event) {
  return dispatchShortcut(event, {Action::Back, Action::Forward, Action::Up, Action::Home, Action::Refresh})
      || m_features.header.widthKey(event)
      || m_features.zoom.key(event)
      || (!event.repeat && dispatchShortcut(event, {Action::ShowSidebar, Action::CreateFolder, Action::CreateFile}));
}

bool PageKeyboard::columnKey(const KeyboardEvent& event) {
  const bool right = matches(luciole::KeybindCommand::MoveRight, event);
  if (!m_miller.enabled() || (!right && !matches(luciole::KeybindCommand::MoveLeft, event))) {
    return false;
  }
  if (right != Style::rtl()) {
    m_features.keys.selectFirstOnLoad();
    if (m_miller.enter()) {
      m_page.focusMiller(m_miller.focused());
      m_features.pane.focusNextFrame();
    } else {
      m_features.keys.cancelPendingCursor();
    }
  } else if (m_page.actionState(Action::Up, m_page.actionRequest(false)).enabled) {
    m_page.dispatchAction(Action::Up);
  }
  return true;
}
