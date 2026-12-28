#pragma once

#include "browser/directory_model.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

struct PointerEvent;
struct wl_surface;
class BatchRenameController;
class DetailsHeaderController;
class DialogDropdown;
class DragDropController;
class FileKeyboardController;
class FilePane;
class InputDispatcher;
class LocationBarController;
class MenuController;
class PageContext;
class RenameController;
class SidebarController;
class StatusBarController;
class SubmenuController;
class TextMenuController;
class WaylandConnection;
class ZoomController;
namespace luciole {
  class MillerColumns;
} // namespace luciole

// Pointer input of the page and its popups: gives each event to the first feature that takes it, in a fixed order,
// and knows where the pointer is on the page.
class PagePointer {
public:
  // The features that take pointer events. The page owns them.
  struct Features {
    BatchRenameController& batchRename;
    DetailsHeaderController& header;
    DialogDropdown& dropdown;
    DragDropController& drags;
    FileKeyboardController& keys;
    LocationBarController& locationBar;
    MenuController& menus;
    FilePane& pane;
    RenameController& renamer;
    SidebarController& sidebar;
    StatusBarController& statusBar;
    SubmenuController& submenus;
    TextMenuController& textMenu;
    ZoomController& zoom;
  };
  PagePointer(PageContext& page, WaylandConnection& connection, luciole::MillerColumns& miller, Features features)
      : m_page(page), m_connection(connection), m_miller(miller), m_features(features) {}

  void handle(const PointerEvent& event);
  // The page lost its pane: releases of buttons pressed before no longer matter.
  void deactivate() { m_swallowedButtons.clear(); }

  // Last position on the page surface; a drag from another window moves it too.
  float x() const { return m_x; }
  float y() const { return m_y; }
  void moveTo(float x, float y) {
    m_x = x;
    m_y = y;
  }

  // Whether `surface` is a popup of the page.
  bool popupOwns(const wl_surface* surface) const;
  // Parts that cover the page there and take its events.
  bool suggestionsContain(float x, float y) const;
  bool drawerContains(float x, float y) const;

  // Keeps the order of a recursive search while the user points at or moves through its results. Call it when focus,
  // layout or a drag changed; `pointerInput` for pointer events.
  void syncSearchOrder(bool pointerInput = false);

private:
  // Clicks outside a popup, and activating the window for a dialog. True when it took the event.
  bool popupPress(const PointerEvent& event);
  // Buttons while a file is renamed inline. True when it took the event.
  bool renameButton(const PointerEvent& event, float x, float y);
  bool openInNewTab(float x, float y);
  bool millerPointer(const PointerEvent& event, float x, float y);
  // Gives the event to `input` without the page's own gestures.
  void overlayPointer(InputDispatcher& input, const PointerEvent& event, float x, float y);
  void dispatch(InputDispatcher& input, const PointerEvent& event, float x, float y);

  PageContext& m_page;
  WaylandConnection& m_connection;
  luciole::MillerColumns& m_miller;
  Features m_features;
  float m_x = 0;
  float m_y = 0;
  // Buttons whose press the inline rename editor took; their release goes nowhere either.
  std::vector<std::uint32_t> m_swallowedButtons;
  std::optional<luciole::EntryId> m_searchEntry;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
