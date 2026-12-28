#include "app/page/page_settings.h"

#include "app/page/archive_controller.h"
#include "app/page/details_header_controller.h"
#include "app/page/file_keyboard_controller.h"
#include "app/page/file_pane.h"
#include "app/page/folder_view_controller.h"
#include "app/page/operations_controller.h"
#include "app/page/page_context.h"
#include "app/page/recent_controller.h"
#include "app/page/settings_controller.h"
#include "app/page/sidebar_controller.h"
#include "app/page/toolbar_controller.h"
#include "app/page/view_controller.h"
#include "app/page/zoom_controller.h"
#include "browser/miller_columns.h"
#include "config/view_preference_writer.h"
#include "platform/desktop_integration.h"
#include "platform/file_launcher.h"
#include "platform/terminal_launcher.h"
#include "thumbnails/preview_service.h"
#include "ui/browser/file_view.h"

#include <algorithm>
#include <chrono>

template <typename Apply> void PageSettings::forEachBrowser(Apply apply) {
  apply(m_services.browser);
  for (const auto& column : m_services.miller.columns()) {
    apply(*column->browser);
  }
}

void PageSettings::load(const luciole::BrowserSettings& initial) {
  if (m_preferences.settings()) {
    m_value = m_preferences.settings()->browser;
  }
  auto& browser = m_services.browser;
  m_features.view.setMode(initial.viewMode);
  m_features.zoom.load(initial);
  browser.setViewDefaults(initial.viewMode, initial.gridIconSize);
  browser.folderMeasures().setSizeLimit(luciole::folderSizeItemLimit(initial.folderSizeLimit));
  browser.folderMeasures().setSizesEnabled(initial.calculateFolderSizes);
  browser.setExpandableFolders(initial.expandableFolders && initial.viewMode == luciole::ViewMode::List);
  browser.setSearchRecursive(initial.typingMode != luciole::TypingMode::Filter);
  m_services.miller.defaultWidth = static_cast<float>(initial.millerColumnWidth);
  m_services.preview.setFolderSizeLimit(luciole::folderSizeItemLimit(initial.folderSizeLimit));
  m_services.preview.setTimeFormat(initial.presentation.timeFormat);
  m_services.preview.setFolderTotals(initial.calculateFolderSizes);
  m_services.terminal.setCommand(initial.terminalCommand);
  m_services.launcher.setTerminalCommand(initial.terminalCommand);
  m_services.listAdapter.setActivationMode(initial.activationMode);
  m_services.gridAdapter.setActivationMode(initial.activationMode);
  m_services.listAdapter.setFolderSizeEnabled(initial.calculateFolderSizes);
  m_features.sidebar.load(initial);
  m_features.header.load(initial);
  m_features.operations.setButtonMode(initial.operationsButton);
  m_features.keys.setTypingMode(initial.typingMode);
}

bool PageSettings::apply(const luciole::BrowserSettings& settings, bool force) {
  m_services.terminal.setCommand(settings.terminalCommand);
  m_services.launcher.setTerminalCommand(settings.terminalCommand);
  const auto before = m_value;
  if (!force && before == settings) {
    return false;
  }
  m_features.view.captureAnchor();
  m_features.pane.cancelGestures();
  if (m_page.contextMenu()) {
    m_page.popups().close();
  }
  auto& browser = m_page.browser();
  // Only the page whose dialog changed the look takes it; the others keep theirs.
  const bool dialog = m_features.dialog.open();
  if (dialog && (force || before.viewMode != settings.viewMode)) {
    browser.setDefaultViewMode(settings.viewMode);
    // A folder with its own Grid/List choice keeps it; only folders without one follow the new default.
    m_features.view.setMode(browser.viewport().mode);
  }
  if (dialog) {
    m_features.zoom.applySettings(before, settings, force);
  }
  if (dialog && (force || before.sort != settings.sort)) {
    m_features.view.setDefaultSort(settings.sort);
  }
  if (dialog
      && (force || before.showHidden != settings.showHidden)
      && browser.model().filter().showHidden != settings.showHidden) {
    browser.toggleHidden();
  }
  if (force || before.showBackups != settings.showBackups) {
    forEachBrowser([&](auto& each) { each.setShowBackups(settings.showBackups); });
  }
  if (force || before.calculateFolderSizes != settings.calculateFolderSizes) {
    m_services.listAdapter.setFolderSizeEnabled(settings.calculateFolderSizes);
    m_services.preview.setFolderTotals(settings.calculateFolderSizes);
    forEachBrowser([&](auto& each) { each.folderMeasures().setSizesEnabled(settings.calculateFolderSizes); });
  }
  auto& miller = m_services.miller;
  if (force || before.millerColumnWidth != settings.millerColumnWidth) {
    miller.defaultWidth = static_cast<float>(settings.millerColumnWidth);
    if (dialog && miller.enabled()) {
      miller.columns()[miller.focused()]->width = miller.defaultWidth;
      miller.columns()[miller.focused()]->fixedWidth = false;
    }
  }
  if (force || before.activationMode != settings.activationMode || before.typingMode != settings.typingMode) {
    m_features.keys.clearTypeahead();
    m_features.keys.setTypingMode(settings.typingMode);
    m_page.setSearchRecursive(settings.typingMode != luciole::TypingMode::Filter);
    m_services.listAdapter.setActivationMode(settings.activationMode);
    m_services.gridAdapter.setActivationMode(settings.activationMode);
  }
  if (force || before.folderSizeLimit != settings.folderSizeLimit) {
    const auto limit = luciole::folderSizeItemLimit(settings.folderSizeLimit);
    forEachBrowser([&](auto& each) { each.folderMeasures().setSizeLimit(limit); });
    m_services.preview.setFolderSizeLimit(limit);
  }
  m_features.operations.setButtonMode(settings.operationsButton);
  m_features.sidebar.applySettings(before, settings, force);
  m_features.recent.setRemember(settings.rememberRecent);
  if (dialog) {
    m_features.header.applySettings(before, settings, force);
  }
  if (force || before.thumbnails != settings.thumbnails) {
    m_services.thumbnails.setOptions(settings.thumbnails);
  }
  if (before.millerShowParents != settings.millerShowParents && miller.enabled()) {
    m_features.pane.restartColumns();
  }
  m_value = settings;
  m_services.preview.setTimeFormat(settings.presentation.timeFormat);
  syncClock();
  if (force
      || before.presentation.dateFormat != settings.presentation.dateFormat
      || before.presentation.timeFormat != settings.presentation.timeFormat) {
    m_features.archive.refreshFormatting();
  }
  m_features.toolbar.applySettings(before);
  m_page.requestSync();
  m_page.surface().requestLayout();
  return true;
}

luciole::BrowserSettings PageSettings::look() const {
  const auto& browser = m_page.browser();
  auto value = m_value;
  value.viewMode = m_features.view.mode();
  value.gridIconSize = static_cast<int>(m_features.zoom.gridIconSize());
  value.listIconSize = m_features.zoom.listSize();
  value.millerIconSize = m_features.zoom.millerSize();
  value.columns = m_features.header.columnVisibility();
  value.columnOrder = m_features.header.columnOrder();
  value.columnWidths = m_features.header.columnWidths();
  // New tabs start from the defaults, not from the current folder's own settings.
  value.sort = m_features.folderView.enabled() ? browser.defaultSort() : browser.model().sort();
  if (m_features.folderView.enabled() && !m_services.miller.enabled()) {
    value.viewMode = browser.defaultViewMode();
  }
  value.showHidden = browser.model().filter().showHidden;
  value.showBackups = browser.model().filter().showBackups;
  return value;
}

bool PageSettings::previewEnabled() const {
  return m_page.choosing() ? m_value.chooserShowPreview : m_value.showPreview;
}

void PageSettings::togglePreview() {
  const bool shown = !previewEnabled();
  const bool choosing = m_page.choosing();
  (choosing ? m_value.chooserShowPreview : m_value.showPreview) = shown;
  m_preferences.submit(
      {{choosing ? luciole::BrowserPreference::ChooserShowPreview : luciole::BrowserPreference::ShowPreview, shown}}
  );
  m_page.surface().requestLayout();
}

void PageSettings::savePreviewWidth(int width) {
  m_value.previewWidth = std::clamp(width, 208, 800);
  m_preferences.submit({{luciole::BrowserPreference::PreviewWidth, m_value.previewWidth}});
  m_page.surface().requestLayout();
}

void PageSettings::syncClock() {
  if (!m_page.visible() || m_value.presentation.dateFormat == luciole::DateFormat::Iso) {
    m_clock.stop();
    return;
  }
  if (!m_clock.active()) {
    m_clock.startRepeating(std::chrono::seconds(60), [this] {
      m_features.archive.refreshFormatting();
      m_page.requestSync();
      m_page.surface().requestLayout();
    });
  }
}
