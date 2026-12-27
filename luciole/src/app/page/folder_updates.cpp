#include "app/page/folder_updates.h"

#include "app/page/drag_drop_controller.h"
#include "app/page/page_context.h"
#include "app/page/rename_controller.h"
#include "app/page/sidebar_controller.h"
#include "browser/miller_columns.h"
#include "ui/browser/places_sidebar.h"
#include "ui/controls/miller_view.h"
#include "ui/controls/virtual_grid_view.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace {
  // Tells the browser which entries are in view, the focused and selected ones first.
  void setVisibleEntries(luciole::BrowserController& browser, const VirtualGridView* grid) {
    constexpr std::size_t kMaxVisible = 32;
    if (browser.monitored() || grid == nullptr) {
      browser.setVisibleEntries({});
      return;
    }
    const auto& model = browser.model();
    const auto& rows = model.rows();
    const auto& selection = model.selection();
    std::vector<luciole::EntryId> ids;
    ids.reserve(std::min(rows.size(), kMaxVisible));
    const auto add = [&](luciole::EntryId id) {
      if (ids.size() < kMaxVisible && !model.treeParent(id).has_value() && !std::ranges::contains(ids, id)) {
        ids.push_back(id);
      }
    };
    if (selection.focused) {
      add(*selection.focused);
    }
    if (const auto first = grid->firstVisibleIndex(); first && *first < rows.size()) {
      const std::size_t columns = std::max<std::size_t>(1, grid->layoutColumnCount());
      const std::size_t span = grid->pageItemStride() + (2 * columns);
      const std::size_t end = *first + std::min(rows.size() - *first, span);
      for (std::size_t index = *first; index < end && ids.size() < kMaxVisible; ++index) {
        if (selection.selected.contains(rows[index])) {
          add(rows[index]);
        }
      }
      for (std::size_t index = *first; index < end && ids.size() < kMaxVisible; ++index) {
        add(rows[index]);
      }
    }
    browser.setVisibleEntries(std::move(ids));
  }
} // namespace

std::vector<luciole::BrowserController*> FolderUpdates::browsers() const {
  std::vector<luciole::BrowserController*> result;
  for (const auto& column : m_miller.columns()) {
    result.push_back(column->browser.get());
  }
  if (result.empty()) {
    result.push_back(&m_browser);
  }
  return result;
}

bool FolderUpdates::shown() const { return m_page.visible() && m_windowVisible && !m_page.overlay(); }

void FolderUpdates::windowVisibilityChanged(bool visible) {
  const bool becameVisible = visible && !m_windowVisible;
  m_windowVisible = visible;
  if (becameVisible) {
    refreshIfStale();
  }
  sync();
}

void FolderUpdates::sync() {
  const bool active = shown();
  const bool deferred = m_drags.dragging()
      || m_drags.externalDragging()
      || m_page.contextMenu() != nullptr
      || (m_renamer.editingFile() && !m_renamer.submittingFile());
  if (m_miller.enabled()) {
    m_browser.setUpdatesDeferred(false);
    m_browser.setPollingActive(false);
    const auto& columns = m_miller.columns();
    for (std::size_t index = 0; index < columns.size(); ++index) {
      auto& browser = *columns[index]->browser;
      browser.setUpdatesDeferred(deferred);
      browser.setPollingActive(active && (index == m_miller.focused() || index + 1 == columns.size()));
    }
  } else {
    m_browser.setUpdatesDeferred(deferred);
    m_browser.setPollingActive(active);
  }
  if (m_sidebar.hasPlaces()) {
    m_sidebar.places().setUpdatesDeferred(deferred);
    m_sidebar.places().setPollingActive(active && m_sidebar.visible());
  }
}

void FolderUpdates::syncVisibleEntries() {
  if (!m_miller.enabled()) {
    setVisibleEntries(m_browser, m_page.fileList());
    return;
  }
  const auto& columns = m_miller.columns();
  for (std::size_t index = 0; index < columns.size(); ++index) {
    const bool polled = index == m_miller.focused() || index + 1 == columns.size();
    setVisibleEntries(*columns[index]->browser, polled ? m_page.millerView().view(index) : nullptr);
  }
}

void FolderUpdates::refreshIfStale() {
  if (!shown()) {
    return;
  }
  for (auto* browser : browsers()) {
    browser->refreshIfStale();
  }
  if (m_sidebar.hasPlaces() && m_sidebar.visible()) {
    m_sidebar.places().refreshIfStale();
  }
}

void FolderUpdates::recheckLinks() {
  for (auto* browser : browsers()) {
    browser->recheckLinks();
  }
  if (m_sidebar.hasPlaces()) {
    m_sidebar.places().recheckLinks();
  }
}

bool FolderUpdates::shows(
    const luciole::BrowserController& controller, const luciole::Location& source, bool treeDescendants
) {
  const auto& current = controller.model().snapshot().location;
  if (!current) {
    return false;
  }
  if (source.parent() == current) {
    return true;
  }
  const bool descendants = !controller.searchQuery().empty() || (treeDescendants && controller.expandableFolders());
  return descendants && source.isInside(*current);
}

void FolderUpdates::refreshRenamed(const luciole::Location& source) {
  for (auto* browser : browsers()) {
    if (shows(*browser, source, !m_miller.enabled())) {
      browser->refresh();
    }
  }
}

void FolderUpdates::notify(const Impact& impact, bool metadataOnly, bool includeMonitored) {
  const bool visible = shown();
  for (auto* browser : browsers()) {
    browser->notifyLocationsChanged(impact, visible, metadataOnly, includeMonitored);
  }
  if (m_sidebar.hasPlaces()) {
    m_sidebar.places().notifyLocationsChanged(
        [&](const luciole::Location& location, const luciole::DirectorySession& session) {
          return impact(location, session, false);
        },
        visible && m_sidebar.visible(), metadataOnly, includeMonitored
    );
  }
}

void FolderUpdates::transfersFinished(const std::vector<luciole::TransferResult>& results) {
  notify([&](const luciole::Location& location, const luciole::DirectorySession&, bool recursive) {
    return luciole::transferImpactOnLocation(results, location, recursive);
  });
}

void FolderUpdates::locationsChanged(
    std::span<const luciole::Location> locations, bool metadataOnly, bool includeMonitored
) {
  notify(
      [&](const luciole::Location& location, const luciole::DirectorySession&, bool recursive) {
        return luciole::locationsImpactOnLocation(locations, location, recursive);
      },
      metadataOnly, includeMonitored
  );
}

void FolderUpdates::aliasesChanged(
    std::span<const luciole::Location> originalLocations, std::span<const luciole::NativeMutationAlias> aliases,
    bool metadataOnly, bool includeMonitored
) {
  notify(
      [&](const luciole::Location& location, const luciole::DirectorySession& session, bool recursive) {
        if (luciole::locationsImpactOnLocation(originalLocations, location, recursive).affected) {
          return luciole::LocationImpact{};
        }
        return luciole::aliasesImpactOnFolder(aliases, session.folderIdentity());
      },
      metadataOnly, includeMonitored
  );
}

bool FolderUpdates::wantsNativeAliases() const {
  return (m_sidebar.hasPlaces() && m_sidebar.places().hasUnmonitoredNative())
      || std::ranges::any_of(browsers(), [](const auto* browser) { return browser->hasUnmonitoredNative(); });
}
