#pragma once

#include "fs/location.h"
#include "fs/transfer_types.h"

#include <functional>
#include <span>
#include <vector>

class DragDropController;
class PageContext;
class RenameController;
class SidebarController;
namespace luciole {
  class BrowserController;
  class DirectorySession;
  class MillerColumns;
} // namespace luciole

// Keeps the folders a page shows current: the view's folder or every Miller column, and the sidebar's tree. Says
// when they poll for changes, holds changes back during gestures, and passes on what file jobs changed.
class FolderUpdates {
public:
  FolderUpdates(
      PageContext& page, luciole::BrowserController& browser, luciole::MillerColumns& miller,
      SidebarController& sidebar, DragDropController& drags, RenameController& renamer
  )
      : m_page(page), m_browser(browser), m_miller(miller), m_sidebar(sidebar), m_drags(drags), m_renamer(renamer) {}

  void windowVisibilityChanged(bool visible);
  // Polls and holds changes back to match the page; call it when the page, a gesture or a menu changed.
  void sync();
  // After layout: polling checks the entries in view one by one.
  void syncVisibleEntries();
  // Reads folders again that changed while the page was hidden.
  void refreshIfStale();
  // Checks where links lead again, after drives changed.
  void recheckLinks();
  // Refreshes every folder showing `source`, also in search results and expanded folders.
  void refreshRenamed(const luciole::Location& source);
  // Whether `controller` lists `source`, or with `treeDescendants` may show it in an expanded folder.
  static bool
  shows(const luciole::BrowserController& controller, const luciole::Location& source, bool treeDescendants);

  // As in OperationHub::Owner.
  void transfersFinished(const std::vector<luciole::TransferResult>& results);
  void locationsChanged(std::span<const luciole::Location> locations, bool metadataOnly, bool includeMonitored);
  void aliasesChanged(
      std::span<const luciole::Location> originalLocations, std::span<const luciole::NativeMutationAlias> aliases,
      bool metadataOnly, bool includeMonitored
  );
  bool wantsNativeAliases() const;

private:
  using Impact = std::function<
      luciole::LocationImpact(const luciole::Location&, const luciole::DirectorySession&, bool recursive)>;

  bool shown() const;
  void notify(const Impact& impact, bool metadataOnly = false, bool includeMonitored = false);
  // The view's browser, or that of every column.
  std::vector<luciole::BrowserController*> browsers() const;

  PageContext& m_page;
  luciole::BrowserController& m_browser;
  luciole::MillerColumns& m_miller;
  SidebarController& m_sidebar;
  DragDropController& m_drags;
  RenameController& m_renamer;
  bool m_windowVisible = true;
};
