#pragma once

#include "browser/places.h"
#include "fs/trash_availability.h"
#include "ui/controls/context_menu.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class MenuController;
class NameDialog;
class PageContext;
class PlaceIconDialog;
class PropertiesController;
class SidebarController;
namespace luciole {
  class ViewPreferenceWriter;
} // namespace luciole

// Edits the sidebar's Places: the context menus of a place and of a separator line, and the dialogs that rename a
// place, change its icon and name a separator's heading.
class PlaceEditController {
public:
  PlaceEditController(
      PageContext& page, luciole::PinService& pins, luciole::ViewPreferenceWriter& preferences, MenuController& menus,
      PropertiesController& properties, SidebarController& sidebar
  )
      : m_page(page), m_pins(pins), m_preferences(preferences), m_menus(menus), m_properties(properties),
        m_sidebar(sidebar) {}

  void openMenu(const luciole::Bookmark& bookmark, float x, float y);
  // The menu of the separator line in front of Places row `before`.
  void openSeparatorMenu(std::size_t before, float x, float y);
  void openRename(const luciole::Bookmark& bookmark);
  // BrowserPage::prepareFrame() hook before syncBrowser(): closes the dialogs whose change was saved, and shows the
  // error of one that was not.
  void sync();

private:
  // Adds or renames the heading of the separator in front of row `before`.
  void openSeparatorHeading(std::size_t before);
  void openIconPicker(const luciole::Bookmark& bookmark);
  void submitRename(std::string label);
  void submitIcon(std::string iconName);
  bool refreshIconTarget();
  // Enables the shown Trash menu's Empty Trash entry once the trash is known to hold something.
  void enableEmptyTrash(std::vector<ContextMenuControlEntry> entries);

  PageContext& m_page;
  luciole::PinService& m_pins;
  luciole::ViewPreferenceWriter& m_preferences;
  MenuController& m_menus;
  PropertiesController& m_properties;
  SidebarController& m_sidebar;
  luciole::TrashAvailability m_trashAvailability;
  NameDialog* m_nameEditor = nullptr;
  std::optional<luciole::Bookmark> m_renameTarget;
  std::optional<std::string> m_pendingLabel;
  PlaceIconDialog* m_iconPicker = nullptr;
  std::optional<luciole::Bookmark> m_iconTarget;
  std::optional<std::string> m_pendingIcon;
  NameDialog* m_headingEditor = nullptr;
};
