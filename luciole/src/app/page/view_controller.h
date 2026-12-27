#pragma once

#include "app/page/view_position.h"
#include "browser/action_registry.h"
#include "browser/browser_controller.h"
#include "model/directory_options.h"

#include <optional>

class DetailsHeaderController;
class FileKeyboardController;
class FolderViewController;
class LocationBarController;
class PageContext;
class RenameController;
class VirtualGridView;
class ZoomController;
namespace luciole {
  class FileViewAdapter;
  class MillerColumns;
  class ViewPreferenceWriter;
} // namespace luciole

// How the page shows its folder: Grid, List or Columns, the order, hidden files, and where the view scrolls.
class ViewController {
public:
  ViewController(
      PageContext& page, luciole::BrowserController& browser, luciole::MillerColumns& miller,
      luciole::ViewPreferenceWriter& preferences, luciole::FileViewAdapter& listAdapter,
      luciole::FileViewAdapter& gridAdapter, FolderViewController& folderView, ZoomController& zoom,
      DetailsHeaderController& header, RenameController& renamer, FileKeyboardController& keys,
      LocationBarController& locationBar
  )
      : m_page(page), m_browser(browser), m_miller(miller), m_preferences(preferences), m_listAdapter(listAdapter),
        m_gridAdapter(gridAdapter), m_folderView(folderView), m_zoom(zoom), m_header(header), m_renamer(renamer),
        m_keys(keys), m_locationBar(locationBar) {}

  luciole::ViewMode mode() const { return m_mode; }
  // Takes the mode of a visited folder or of changed settings; the page syncs anyway.
  void setMode(luciole::ViewMode mode) { m_mode = mode; }
  // Shows `mode` without saving it anywhere.
  void show(luciole::ViewMode mode);
  // The user picked `mode`: saves it for the folder or as the default.
  void choose(luciole::ViewMode mode);

  // Frame: the file list shows mode() once apply() ran. In Columns that hides the list, in favor of the columns.
  bool applied() const { return m_applied == m_mode; }
  void invalidate() { m_applied.reset(); }
  void apply(VirtualGridView& list);
  // Sizes the list's cells for the mode, icon size and density.
  void sizeCells(VirtualGridView& list) const;
  float cellHeight() const;

  // Runs a sort or grouping action.
  void sort(luciole::BrowserAction action);
  // Sets the default sort of every controller; folders with their own keep it.
  void setDefaultSort(luciole::SortOptions options);
  // The visible order changed: show the beginning of the new order.
  void orderChanged();
  void toggleHidden();

  ViewPosition& position() { return m_position; }
  // Keeps the first visible item in view across the next layout change.
  void captureAnchor();
  // Cancels file pointer gestures, drops the view anchor and scrolls the file list to the top.
  void reset();
  // What to restore when the folder is visited again.
  luciole::BrowseViewport viewport() const;

private:
  void changeSort(luciole::SortOptions options);

  PageContext& m_page;
  luciole::BrowserController& m_browser;
  luciole::MillerColumns& m_miller;
  luciole::ViewPreferenceWriter& m_preferences;
  luciole::FileViewAdapter& m_listAdapter;
  luciole::FileViewAdapter& m_gridAdapter;
  FolderViewController& m_folderView;
  ZoomController& m_zoom;
  DetailsHeaderController& m_header;
  RenameController& m_renamer;
  FileKeyboardController& m_keys;
  LocationBarController& m_locationBar;
  luciole::ViewMode m_mode = luciole::ViewMode::Grid;
  std::optional<luciole::ViewMode> m_applied;
  ViewPosition m_position;
};
