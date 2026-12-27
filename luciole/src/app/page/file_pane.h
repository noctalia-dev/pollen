#pragma once

#include "browser/directory_model.h"
#include "browser/tab_workspace.h"
#include "render/scene/node.h"
#include "ui/browser/file_tooltip.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

class DetailsHeaderController;
class DragDropController;
class FileKeyboardController;
class Flex;
class MenuController;
class MillerView;
class PageContext;
class RenameController;
class StatusBarController;
class ViewController;
class VirtualGridView;
class WaylandConnection;
class ZoomController;
namespace luciole {
  class BrowserController;
  class FileIconCache;
  class FileViewAdapter;
  class MillerColumns;
  class ThumbnailService;
  class ViewPreferenceWriter;
} // namespace luciole

// The pane that shows the folder: the file list for Grid and List, or the Miller columns. Starts and ends Column view,
// and knows which list has the page's focus.
class FilePane {
public:
  // The features shown in the pane or fed by it. The page owns them.
  struct Features {
    DetailsHeaderController& header;
    DragDropController& drags;
    FileKeyboardController& keys;
    MenuController& menus;
    RenameController& renamer;
    StatusBarController& statusBar;
    ViewController& view;
    ZoomController& zoom;
  };
  struct Adapters {
    luciole::FileViewAdapter& list;
    luciole::FileViewAdapter& grid;
  };
  FilePane(
      PageContext& page, WaylandConnection& connection, luciole::BrowserController& browser,
      luciole::MillerColumns& miller, Adapters adapters, luciole::FileIconCache& icons,
      luciole::ThumbnailService& thumbnails, luciole::ViewPreferenceWriter& preferences, Features features
  )
      : m_page(page), m_connection(connection), m_browser(browser), m_miller(miller), m_adapters(adapters),
        m_icons(icons), m_thumbnails(thumbnails), m_preferences(preferences), m_features(features) {}

  // Connects the adapters' activation, menus and drags.
  void connect();
  // A file picker returns files instead of dragging them.
  void disableDrags();
  std::unique_ptr<Flex> build();
  bool built() const { return m_list != nullptr; }
  Flex& root() const { return *m_root; }
  // The focused file list: the plain one, or that of the focused column. Null before build().
  VirtualGridView* list() const { return m_list; }
  MillerView& columns() const { return *m_columns; }
  // A column's divider is dragged.
  bool resizing() const;

  // Focuses a column; `reveal` scrolls it into view.
  void focusColumn(std::size_t index, bool reveal);
  // Gives the list keyboard focus, if the page is the active pane.
  void focus();
  // The same on the next frame, once the focused column is shown.
  void focusNextFrame() { m_focusPending = true; }
  // Starts Column view again on the next frame, for settings that apply when it starts.
  void restartColumns() { m_restartColumns = true; }

  // Frame, in this order. Starts or ends Column view to match the view mode; returns true when it ended.
  bool syncMode();
  void loadColumns();
  // Follows the focused column. `dirty` when the page syncs to its browser in this frame.
  void syncFocus(bool dirty);
  // True when the focused browser visited another folder, or is another browser, since the last call.
  bool takeVisit();
  // Sizes and rows of the list, once the page synced to the browser.
  void syncCells();
  void syncRows();
  // Layout: shows the list or the columns, after the view mode changed.
  void applyMode();
  void finishLayout();

  // The page is hidden: drops the bound rows, so their thumbnails can go.
  void suspend();
  void cancelGestures();
  void setRenamingEntry(std::optional<luciole::EntryId> entry, bool cancelGesture);
  std::optional<LayoutRect> entryNameRect(luciole::EntryId id, float singleLineHeight) const;
  std::optional<luciole::FileTooltipTarget> tooltipAt(float x, float y, luciole::TabId page) const;

private:
  void activate(luciole::EntryId id);
  // Another list takes the focus: nothing of the previous one's scroll, keys or visit applies to it.
  void focusMoved();

  PageContext& m_page;
  WaylandConnection& m_connection;
  luciole::BrowserController& m_browser;
  luciole::MillerColumns& m_miller;
  Adapters m_adapters;
  luciole::FileIconCache& m_icons;
  luciole::ThumbnailService& m_thumbnails;
  luciole::ViewPreferenceWriter& m_preferences;
  Features m_features;
  Flex* m_root = nullptr;
  MillerView* m_columns = nullptr;
  VirtualGridView* m_plainList = nullptr;
  VirtualGridView* m_list = nullptr;
  bool m_focusPending = false;
  bool m_restartColumns = false;
  const luciole::BrowserController* m_lastBrowser = nullptr;
  std::uint64_t m_visitSerial = 0;
  // The listing whose files the thumbnail service was last told about.
  std::uint64_t m_thumbnailContext = 0;
  std::uint64_t m_thumbnailGeneration = 0;
};
