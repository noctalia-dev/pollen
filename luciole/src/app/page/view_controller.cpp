#include "app/page/view_controller.h"

#include "app/page/details_header_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/folder_view_controller.h"
#include "app/page/location_bar_controller.h"
#include "app/page/page_context.h"
#include "app/page/rename_controller.h"
#include "app/page/zoom_controller.h"
#include "browser/miller_columns.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_dispatcher.h"
#include "ui/browser/file_view.h"
#include "ui/browser/file_view_metrics.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/virtual_grid_view.h"

void ViewController::show(luciole::ViewMode mode) {
  if (mode == m_mode) {
    return;
  }
  m_renamer.commitOrCancelInline();
  m_position.forgetAnchor();
  captureAnchor();
  m_mode = mode;
  m_page.requestSync();
}

void ViewController::choose(luciole::ViewMode mode) {
  if (mode == m_mode) {
    return;
  }
  m_renamer.commitOrCancelInline();
  // Taking focus from a text field would end its edit and drop the path being typed.
  if (auto* list = m_page.fileList(); list != nullptr && !m_locationBar.textFocused()) {
    m_page.dispatcher().setFocus(list->focusArea());
  }
  if (m_folderView.saveViewMode(mode)) {
    return;
  }
  show(mode);
  if (m_page.choosing()) {
    m_preferences.submit({{luciole::BrowserPreference::ChooserViewMode, mode}});
  } else {
    m_preferences.save(mode);
  }
  m_page.browser().setDefaultViewMode(m_mode);
  // Leaving Columns shows the current folder's own Grid/List choice, if it has one.
  show(m_page.browser().viewport().mode);
}

void ViewController::apply(VirtualGridView& list) {
  m_listAdapter.onPointerCancel();
  m_gridAdapter.onPointerCancel();
  m_applied = m_mode;
  if (m_miller.enabled()) {
    list.setVisible(false);
    list.setParticipatesInLayout(false);
    list.setAdapter(nullptr);
    return;
  }
  const bool grid = m_mode == luciole::ViewMode::Grid;
  list.setAdapter(grid ? &m_gridAdapter : &m_listAdapter);
  list.setColumns(grid ? 0 : 1);
  sizeCells(list);
}

void ViewController::sizeCells(VirtualGridView& list) const {
  const bool grid = m_mode == luciole::ViewMode::Grid;
  const auto metrics = luciole::gridMetrics(m_zoom.gridIconSize(), m_page.settings().presentation, false);
  list.setCellHeight(cellHeight());
  list.setMinCellWidth(metrics.minWidth);
  list.setColumnGap(grid ? metrics.gap : 0.0F);
  list.setRowGap(grid ? metrics.gap : m_mode == luciole::ViewMode::Miller ? 0.0F : 2.0F);
}

float ViewController::cellHeight() const {
  const auto& browser = m_page.browser();
  const auto& presentation = m_page.settings().presentation;
  const auto& location = browser.model().snapshot().location;
  const bool context = (browser.searchRecursive() && !browser.searchQuery().empty())
      || (location && (location->isTrash() || location->isRecent()));
  if (m_mode != luciole::ViewMode::Grid) {
    return luciole::fileRowHeight(presentation, context, m_zoom.rowIconSize());
  }
  auto& renderer = m_page.surface().renderTarget().renderer();
  return luciole::gridMetrics(renderer, m_zoom.gridIconSize(), presentation, context).height;
}

void ViewController::sort(luciole::BrowserAction action) {
  using Action = luciole::BrowserAction;
  auto options = m_page.browser().model().sort();
  const auto field = luciole::sortActionField(action);
  if (action == Action::Ascending || action == Action::Descending) {
    options.descending = action == Action::Descending;
  } else if (action == Action::FoldersFirst) {
    options.directoriesFirst = !options.directoriesFirst;
  } else if (action == Action::HiddenLast) {
    options.hiddenLast = !options.hiddenLast;
  } else if (action == Action::GroupNone || action == Action::GroupType || action == Action::GroupModified) {
    options.grouping = action == Action::GroupType ? luciole::Grouping::Type
        : action == Action::GroupModified          ? luciole::Grouping::Modified
                                                   : luciole::Grouping::None;
  } else if (field && options.field != *field) {
    options.field = *field;
    options.descending = false;
  }
  changeSort(options);
}

void ViewController::setDefaultSort(luciole::SortOptions options) {
  const auto before = m_page.browser().model().sort();
  m_browser.setDefaultSort(options);
  for (const auto& column : m_miller.columns()) {
    column->browser->setDefaultSort(options);
  }
  if (m_page.browser().model().sort() != before) {
    orderChanged();
  }
}

void ViewController::changeSort(luciole::SortOptions options) {
  const auto before = m_page.browser().model().sort();
  if (options == before) {
    return;
  }
  if (!m_folderView.saveSort(options)) {
    const auto& folder = m_page.browser().model().snapshot().location;
    if (folder && folder->isRecent()) {
      // Re-sorting Recent leaves the default for folders alone.
      m_browser.setRecentSort(options);
      for (const auto& column : m_miller.columns()) {
        column->browser->setRecentSort(options);
      }
      if (m_page.browser().model().sort() != before) {
        orderChanged();
      }
    } else {
      setDefaultSort(options);
      if (m_page.choosing()) {
        m_preferences.submit({
            {luciole::BrowserPreference::ChooserSortBy, options.field},
            {luciole::BrowserPreference::ChooserSortDescending, options.descending},
            {luciole::BrowserPreference::ChooserDirectoriesFirst, options.directoriesFirst},
            {luciole::BrowserPreference::ChooserHiddenLast, options.hiddenLast},
        });
      } else {
        m_preferences.saveSort(options);
      }
    }
  }
  m_page.dispatcher().setFocus(m_page.fileList()->focusArea());
}

void ViewController::orderChanged() {
  // An explicit reorder starts at the new beginning, rather than following the old first visible item.
  m_position.showStart();
  m_keys.resetReveal();
  m_listAdapter.onPointerCancel();
  m_gridAdapter.onPointerCancel();
}

void ViewController::toggleHidden() {
  auto& browser = m_page.browser();
  browser.toggleHidden();
  const bool show = browser.model().filter().showHidden;
  for (const auto& column : m_miller.columns()) {
    if (column->browser->model().filter().showHidden != show) {
      column->browser->toggleHidden();
    }
  }
  if (m_page.choosing()) {
    m_preferences.submit({{luciole::BrowserPreference::ChooserShowHidden, show}});
  } else {
    m_preferences.saveShowHidden(show);
  }
}

void ViewController::captureAnchor() {
  if (const auto* list = m_page.fileList()) {
    m_position.capture(*list, m_page.browser().model());
  }
}

void ViewController::reset() {
  m_listAdapter.onPointerCancel();
  m_gridAdapter.onPointerCancel();
  m_position.forgetAnchor();
  m_page.fileList()->scrollView().requestScrollToOffset(0);
}

luciole::BrowseViewport ViewController::viewport() const {
  const auto& model = m_page.browser().model();
  luciole::BrowseViewport viewport{.mode = m_mode, .iconSize = static_cast<int>(m_zoom.gridIconSize())};
  viewport.grouped = !model.groupStarts().empty();
  if (auto* list = m_page.fileList()) {
    viewport.vertical = list->scrollView().scrollOffset();
    viewport.horizontal = m_header.offset();
    viewport.withinRow = list->firstVisibleOffset();
    if (const auto first = list->firstVisibleIndex(); first && *first < model.rows().size()) {
      viewport.first = model.rows()[*first];
    }
  }
  return viewport;
}
