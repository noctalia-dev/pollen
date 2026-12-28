#pragma once

#include "browser/action_registry.h"
#include "fs/directory_entries.h"

#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

struct KeyboardEvent;
class ArchiveController;
class DetailsHeaderController;
class DialogDropdown;
class DiskUsageController;
class DragDropController;
class FileKeyboardController;
class FilePane;
class FolderIconController;
class LocationBarController;
class MenuController;
class PageContext;
class PagePointer;
class PreviewController;
class PropertiesController;
class RenameController;
class SettingsController;
class ShortcutsController;
class SidebarController;
class TextMenuController;
class TrashController;
class WaylandConnection;
class ZoomController;
namespace luciole {
  class MillerColumns;
} // namespace luciole

// A FileChooser portal page: `open` receives every Open but a single folder, which still navigates; `cancel` receives
// an Escape nothing else consumed.
struct ChooserHooks {
  std::function<void(const std::vector<luciole::DirectoryEntry>&)> open;
  std::function<void()> cancel;
};

// Keyboard input of the page and its popups: gives each key to the first feature that takes it, in a fixed order.
class PageKeyboard {
public:
  // The features that take keys. The page owns them.
  struct Features {
    ArchiveController& archive;
    DialogDropdown& dropdown;
    DiskUsageController& diskUsage;
    DragDropController& drags;
    FolderIconController& folderIcon;
    DetailsHeaderController& header;
    FileKeyboardController& keys;
    LocationBarController& locationBar;
    MenuController& menus;
    FilePane& pane;
    PagePointer& pointer;
    PreviewController& preview;
    PropertiesController& properties;
    RenameController& renamer;
    SettingsController& settings;
    ShortcutsController& shortcuts;
    SidebarController& sidebar;
    TextMenuController& textMenu;
    TrashController& trash;
    ZoomController& zoom;
  };
  PageKeyboard(PageContext& page, WaylandConnection& connection, luciole::MillerColumns& miller, Features features)
      : m_page(page), m_connection(connection), m_miller(miller), m_features(features) {}

  void setChooser(ChooserHooks chooser) { m_chooser = std::move(chooser); }
  bool choosing() const { return static_cast<bool>(m_chooser.open); }

  void handle(const KeyboardEvent& event);

private:
  using Action = luciole::BrowserAction;

  // Each returns true when it took the key.
  bool cancelGesture(const KeyboardEvent& event);
  void popupKey(const KeyboardEvent& event);
  bool chooserKey(const KeyboardEvent& event);
  bool shortcutKey(const KeyboardEvent& event);
  bool administratorKey(const KeyboardEvent& event);
  bool windowKey(const KeyboardEvent& event);
  bool navigationKey(const KeyboardEvent& event);
  bool columnKey(const KeyboardEvent& event);
  // Dispatches the first of `actions` whose table shortcut matches the key.
  bool dispatchShortcut(const KeyboardEvent& event, std::initializer_list<Action> actions);
  bool listFocused() const;

  PageContext& m_page;
  WaylandConnection& m_connection;
  luciole::MillerColumns& m_miller;
  Features m_features;
  ChooserHooks m_chooser;
};
