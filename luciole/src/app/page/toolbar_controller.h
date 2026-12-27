#pragma once

#include "model/toolbar_layout.h"
#include "render/scene/node.h"

#include <array>
#include <memory>

class Button;
class Flex;
class LocationBarController;
class MenuController;
class OperationsController;
class PageContext;
class Segmented;
class SidebarController;
namespace luciole {
  struct BrowserSettings;
  class ViewPreferenceWriter;
} // namespace luciole

// The page's navigation toolbar: its buttons, their saved order and visibility, and its context menu. The window of
// the active page shows it.
class ToolbarController {
public:
  ToolbarController(
      PageContext& page, SidebarController& sidebar, LocationBarController& locationBar,
      OperationsController& operations, MenuController& menus, luciole::ViewPreferenceWriter& preferences
  );

  std::unique_ptr<Flex> build();
  // Null until built.
  Flex* root() const { return m_root; }
  // The page's settings changed from `before`.
  void applySettings(const luciole::BrowserSettings& before);
  // Shows the folder's sort, view mode and available actions; `folderSort`: the sort is this folder's own.
  void sync(bool folderSort);

  Node& upButton();
  // Scene rectangle of the view options button.
  LayoutRect menuAnchor() const;
  bool itemShown(luciole::ToolbarItem item) const;

private:
  // Places the items in the saved order.
  void arrange();
  // Hides the buttons that Settings turns off.
  void showButtons();
  // Opens the toolbar menu for the item under a right-click that the item itself left unhandled.
  void openMenuAt(float sceneX, float sceneY);
  // Moves `item` along the toolbar, shows or hides toolbar buttons, and resets the order.
  void openMenu(const LayoutRect& anchor, luciole::ToolbarItem item);

  PageContext& m_page;
  SidebarController& m_sidebar;
  LocationBarController& m_locationBar;
  OperationsController& m_operations;
  MenuController& m_menus;
  luciole::ViewPreferenceWriter& m_preferences;
  Flex* m_root = nullptr;
  Flex* m_content = nullptr;
  std::array<Node*, luciole::kToolbarItemCount> m_items{};
  Button* m_back = nullptr;
  Button* m_forward = nullptr;
  Button* m_up = nullptr;
  Button* m_newFolderButton = nullptr;
  Button* m_emptyTrashButton = nullptr;
  Button* m_sortButton = nullptr;
  Segmented* m_viewSwitch = nullptr;
  Button* m_menuButton = nullptr;
};
