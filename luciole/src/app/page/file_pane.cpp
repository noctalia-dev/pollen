#include "app/page/file_pane.h"

#include "app/page/details_header_controller.h"
#include "app/page/drag_drop_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/menu_controller.h"
#include "app/page/page_context.h"
#include "app/page/rename_controller.h"
#include "app/page/status_bar_controller.h"
#include "app/page/view_controller.h"
#include "app/page/zoom_controller.h"
#include "browser/miller_columns.h"
#include "clipboard/text_clipboard.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "core/input/key_modifiers.h"
#include "core/ui_phase.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "thumbnails/thumbnail_service.h"
#include "ui/browser/file_view.h"
#include "ui/browser/file_view_metrics.h"
#include "ui/builders.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/virtual_grid_view.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

void FilePane::connect() {
  for (auto* adapter : {&m_adapters.list, &m_adapters.grid}) {
    adapter->setCutPredicate([this](const luciole::Location& location) { return m_page.clipboard().isCut(location); });
    adapter->setActivateCallback([this](luciole::EntryId id) { activate(id); });
    adapter->setContextCallback([this](std::optional<luciole::EntryId> id, float x, float y) {
      m_features.menus.openFileMenu(id, x, y);
    });
    adapter->setDragCallback(
        [this](const std::vector<luciole::EntryId>& ids) { m_features.drags.startFileDrag(ids); },
        [this] { m_features.drags.cancelFileDrag(); }
    );
  }
}

void FilePane::disableDrags() {
  for (auto* adapter : {&m_adapters.list, &m_adapters.grid}) {
    adapter->setDragCallback([](const std::vector<luciole::EntryId>&) {}, [] {});
  }
}

void FilePane::activate(luciole::EntryId id) {
  auto request = m_page.actionRequest(false);
  if (const auto* entry = m_page.browser().model().entry(id)) {
    request.targets.push_back({id, entry->location()});
  }
  m_page.dispatchAction(
      m_connection.keyboardModifiers() == KeyMod::Alt ? luciole::BrowserAction::Properties
                                                      : luciole::BrowserAction::Open,
      request
  );
}

std::unique_ptr<Flex> FilePane::build() {
  auto content = ui::column(
      {.out = &m_root, .align = FlexAlign::Stretch, .gap = Style::spaceXs, .padding = Style::spaceSm, .flexGrow = 1.0F},
      m_features.header.buildHeader(), m_features.statusBar.buildNotice(),
      ui::virtualGridView(
          {.out = &m_plainList,
           .columns = 1,
           .cellHeight = 36.0F,
           .squareCells = false,
           .columnGap = 0.0F,
           .rowGap = 2.0F,
           .adapter = &m_adapters.list,
           .flexGrow = 1.0F,
           .configure = [this](VirtualGridView& list) {
             // The pane has no margin wide enough for the scrollbar.
             list.scrollView().setScrollbarInside(true);
             list.setContentInsetH(luciole::fileListInset(false));
             list.focusArea()->setRetainsFocusOnPointerRelease(true);
             list.focusArea()->setTextInputClient(&m_features.keys);
             list.focusArea()->setOnFocusGain([this] {
               // Every keyboard route in (Tab from any handler, Cancel) shows the cursor; a click does not.
               if (InputDispatcher::keyboardModality()) {
                 m_features.keys.focusEntered();
               }
               m_page.requestSync();
             });
             list.focusArea()->setOnFocusLoss([this] { m_page.requestSync(); });
             list.focusArea()->setOnKeyboardModalityChange([this] { m_page.requestSync(); });
           }}
      )
  );
  m_list = m_plainList;
  auto columns = std::make_unique<MillerView>(m_miller, m_icons, m_thumbnails);
  m_columns = columns.get();
  columns->setVisible(false);
  columns->setParticipatesInLayout(false);
  columns->modifiers = [this] { return m_connection.keyboardModifiers(); };
  columns->keyboardFocus = [this] { return m_features.keys.showsCursor(); };
  columns->cut = [this](const luciole::Location& location) { return m_page.clipboard().isCut(location); };
  columns->focus = [this](std::size_t index) { focusColumn(index, true); };
  columns->activate = [this](luciole::EntryId id) { activate(id); };
  columns->context = [this](std::optional<luciole::EntryId> entry, float x, float y) {
    // A column's background stands for its own folder, so the columns after it close.
    if (!entry) {
      m_page.browser().model().clearSelection();
      m_miller.synchronize();
    }
    m_features.menus.openFileMenu(entry, x, y);
  };
  columns->drag = [this](const std::vector<luciole::EntryId>& ids) { m_features.drags.startFileDrag(ids); };
  columns->cancelDrag = [this] { m_features.drags.cancelLocalDrag(); };
  columns->resized = [this](int width) {
    m_miller.defaultWidth = static_cast<float>(width);
    m_preferences.submit({{luciole::BrowserPreference::MillerColumnWidth, width}});
  };
  columns->textInputClient = &m_features.keys;
  columns->requestUpdate = [this] { m_page.surface().requestUpdate(); };
  content->addChild(std::move(columns));
  content->addChild(m_features.header.buildScrollbar());
  m_features.renamer.buildInlineEditor(*content);
  return content;
}

bool FilePane::resizing() const { return m_columns != nullptr && m_columns->resizing(); }

void FilePane::focusMoved() {
  m_features.keys.clearTypeahead();
  m_visitSerial = 0;
  m_features.view.position().restore(std::nullopt);
  m_features.keys.resetReveal();
  m_thumbnailContext = 0;
}

void FilePane::focusColumn(std::size_t index, bool reveal) {
  if (!m_columns || index >= m_miller.columns().size()) {
    return;
  }
  if (index != m_miller.focused()) {
    m_features.renamer.commitOrCancelInline();
  }
  const bool changed = m_miller.focus(index);
  if (auto* list = m_columns->focusedView()) {
    m_list = list;
  } else {
    m_focusPending = true;
  }
  if (changed) {
    focusMoved();
    if (reveal) {
      m_columns->revealFocused();
    }
    m_page.requestSync();
  }
}

void FilePane::focus() {
  // The window has one focus: an inactive pane must not take it from the active one.
  if (!m_list || !m_page.active()) {
    return;
  }
  m_page.dispatcher().setFocus(m_list->focusArea());
  // Focus moved by code after keyboard input shows the cursor; a click clears it in the pointer handler.
  if (InputDispatcher::keyboardModality()) {
    m_features.keys.setKeyboardFocus(true);
    m_page.requestSync();
  }
}

bool FilePane::syncMode() {
  const bool columns = m_features.view.mode() == luciole::ViewMode::Miller;
  if (std::exchange(m_restartColumns, false) && columns && m_miller.enabled()) {
    m_features.renamer.commitOrCancelInline();
    m_browser.duplicateFrom(m_miller.active());
    m_miller.clear();
    m_list = m_plainList;
  }
  if (columns && !m_miller.enabled()) {
    m_features.renamer.commitOrCancelInline();
    m_miller.start(m_browser, m_page.settings().millerShowParents);
    if (m_miller.enabled()) {
      m_browser.stop();
    }
  } else if (!columns && m_miller.enabled()) {
    m_features.renamer.commitOrCancelInline();
    m_browser.duplicateFrom(m_miller.active());
    m_browser.setDefaultViewMode(m_features.view.mode());
    m_miller.clear();
    m_list = m_plainList;
    m_focusPending = true;
    return true;
  }
  return false;
}

void FilePane::loadColumns() {
  if (m_page.visible()) {
    m_columns->loadVisible();
  }
  m_miller.synchronize();
}

void FilePane::syncFocus(bool dirty) {
  const auto* browser = &m_page.browser();
  if (dirty || !m_features.view.applied()) {
    const bool restoreFocus = m_miller.enabled()
        && m_lastBrowser != browser
        && m_list
        && m_page.dispatcher().focusedArea() == m_list->focusArea();
    UiPhaseScope phase(UiPhase::Layout);
    m_columns->activationMode = m_page.settings().activationMode;
    m_columns->presentation = m_page.settings().presentation;
    m_columns->iconSize = m_features.zoom.millerSize();
    m_columns->synchronize();
    if (auto* list = m_columns->focusedView()) {
      m_list = list;
    }
    if (m_lastBrowser != browser) {
      m_lastBrowser = browser;
      focusMoved();
    }
    m_focusPending = m_focusPending || restoreFocus;
  }
  if (std::exchange(m_focusPending, false)) {
    m_columns->revealFocused();
    focus();
  }
  if (m_miller.enabled() && dirty) {
    for (const auto& column : m_miller.columns()) {
      m_thumbnails.synchronizeSources(column->browser->model().snapshot());
    }
  }
  const auto& snapshot = browser->model().snapshot();
  if (m_thumbnailContext != browser->contextSerial() || snapshot.generation != m_thumbnailGeneration) {
    m_thumbnailGeneration = snapshot.generation;
    m_thumbnailContext = browser->contextSerial();
    m_thumbnails.synchronizeSources(snapshot);
  }
}

bool FilePane::takeVisit() {
  const auto serial = m_page.browser().visitSerial();
  return std::exchange(m_visitSerial, serial) != serial;
}

void FilePane::syncCells() {
  m_features.view.sizeCells(*m_list);
  m_adapters.grid.setGridIconSize(m_features.zoom.gridIconSize());
  m_adapters.list.setRowIconSize(m_features.zoom.listSize());
  const auto readOnly = m_page.browser().model().snapshot().metadata.filesystem.readOnly;
  for (auto* adapter : {&m_adapters.list, &m_adapters.grid}) {
    adapter->setPresentation(m_page.settings().presentation, readOnly);
  }
}

void FilePane::syncRows() {
  const auto& model = m_page.browser().model();
  if (!m_miller.enabled()) {
    m_list->setVisible(!model.rows().empty());
    m_list->setParticipatesInLayout(!model.rows().empty());
  }
  const auto rowOf = [&](luciole::EntryId id) -> std::optional<std::size_t> {
    const auto found = std::ranges::find(model.rows(), id);
    return found != model.rows().end() ? std::optional(static_cast<std::size_t>(found - model.rows().begin()))
                                       : std::nullopt;
  };
  const auto& focused = model.selection().focused;
  m_list->setSelectedIndex(focused ? rowOf(*focused) : std::nullopt, false);
  m_list->notifyDataChanged();
  m_features.renamer.applyPendingReveal();
  if (const auto reveal = m_features.keys.takeReveal(); reveal && focused == reveal) {
    if (const auto row = rowOf(*reveal)) {
      m_list->scrollToIndex(*row);
    }
  }
}

void FilePane::applyMode() {
  if (m_features.view.applied()) {
    return;
  }
  m_columns->setVisible(m_miller.enabled());
  m_columns->setParticipatesInLayout(m_miller.enabled());
  if (!m_miller.enabled()) {
    m_list = m_plainList;
  }
  m_features.view.apply(*m_plainList);
}

void FilePane::finishLayout() {
  if (!m_miller.enabled()) {
    (m_features.view.mode() == luciole::ViewMode::Grid ? m_adapters.grid : m_adapters.list).finishLayout();
  }
}

void FilePane::suspend() {
  m_list->setAdapter(nullptr);
  m_columns->suspend();
  m_thumbnailContext = 0;
  m_thumbnailGeneration = 0;
}

void FilePane::cancelGestures() {
  if (m_list) {
    m_list->cancelPointerGesture();
  }
  m_page.dispatcher().cancelPointerCapture();
  m_adapters.list.onPointerCancel();
  m_adapters.grid.onPointerCancel();
}

void FilePane::setRenamingEntry(std::optional<luciole::EntryId> entry, bool cancelGesture) {
  if (entry && cancelGesture) {
    cancelGestures();
  }
  const auto plain = m_miller.enabled() ? std::nullopt : entry;
  m_adapters.list.setRenamingEntry(plain);
  m_adapters.grid.setRenamingEntry(plain);
  if (m_columns != nullptr) {
    m_columns->setRenamingEntry(m_miller.enabled() ? entry : std::nullopt);
  }
}

std::optional<LayoutRect> FilePane::entryNameRect(luciole::EntryId id, float singleLineHeight) const {
  if (m_miller.enabled()) {
    return m_columns != nullptr ? m_columns->entryNameRect(id, singleLineHeight) : std::nullopt;
  }
  return (m_features.view.mode() == luciole::ViewMode::Grid ? m_adapters.grid : m_adapters.list)
      .entryNameRect(id, singleLineHeight);
}

std::optional<luciole::FileTooltipTarget> FilePane::tooltipAt(float x, float y, luciole::TabId page) const {
  const luciole::BrowserController* browser = &m_page.browser();
  const VirtualGridView* list = m_list;
  std::uint64_t columnId = 0;
  if (m_miller.enabled()) {
    const auto index = m_columns->columnAt(x, y);
    if (!index) {
      return std::nullopt;
    }
    const auto& column = *m_miller.columns()[*index];
    browser = column.browser.get();
    columnId = column.id;
    list = m_columns->view(*index);
  }
  const auto& model = browser->model();
  if (!model.selectionAvailable()) {
    return std::nullopt;
  }
  const auto index = list ? list->itemAtScene(x, y) : std::nullopt;
  const auto bounds = index ? list->itemRect(*index) : std::nullopt;
  if (!bounds || *index >= model.rows().size()) {
    return std::nullopt;
  }
  if (m_features.view.mode() == luciole::ViewMode::Grid) {
    float centerX = 0, centerY = 0;
    list->absoluteAnchorForIndex(*index, centerX, centerY);
    const float height = m_features.view.cellHeight();
    if (!m_adapters.grid.itemHitTest(
            *index, x - centerX + bounds->width * 0.5F, y - centerY + height * 0.5F, bounds->width, height
        )) {
      return std::nullopt;
    }
  }
  const auto* entry = model.entry(model.rows()[*index]);
  if (!entry) {
    return std::nullopt;
  }
  return luciole::FileTooltipTarget{
      .context = std::format("{}:{}:{}", page, columnId, browser->contextSerial()),
      .entry = *entry,
      .typeLabel = std::string(model.typeLabel(entry->id)),
      .timeFormat = m_page.settings().presentation.timeFormat,
  };
}
