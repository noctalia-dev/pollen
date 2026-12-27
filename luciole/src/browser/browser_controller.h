#pragma once

#include "browser/directory_model.h"
#include "browser/folder_measures.h"
#include "fs/background_job.h"
#include "fs/cancel_token.h"
#include "fs/location_mount.h"
#include "fs/native_listing.h"
#include "fs/recursive_search.h"
#include "fs/transfer_types.h"

#include <glib.h>

namespace luciole {
  class DirectoryTree;
  class DriveMonitor;
  class FolderViewService;
  struct TreeRowInfo;
  struct BrowseViewport {
    ViewMode mode = ViewMode::Grid;
    int iconSize = kDefaultGridIconSize;
    float vertical = 0;
    float horizontal = 0;
    float withinRow = 0;
    std::optional<EntryId> first = std::nullopt;
    bool grouped = false;
  };

  class BrowserController {
  public:
    BrowserController(
        SortOptions sort, bool showHidden, bool showBackups = true, DirectorySession::MediaFactsCheck mediaFacts = {},
        const FolderTotalsService::NetworkFilesystemCheck& networkCheck = [](const std::string& path) {
          return luciole::networkFilesystem(path);
        }
    );
    ~BrowserController();
    BrowserController(const BrowserController&) = delete;
    BrowserController& operator=(const BrowserController&) = delete;

    void setChangedCallback(std::function<void()> callback);
    void setFileActivatedCallback(std::function<void(const Location&)> callback);
    void open(const Location& location);
    // Keeps the current folder while a device unlocks. Navigation cancels the pending request.
    void openDrive(DriveMonitor& drives, const std::string& key, std::function<void(std::string)> done);
    bool openText(const std::string& text);
    // A native launch argument may be an archive. Open its parent before handing it to the archive browser.
    void openLaunchLocation(const Location& location, std::function<void(const Location&)> browse);
    // Like openText, but a path to a file opens its folder and then passes the file to `revealFile`. The type check
    // runs in the background; a newer typed location or any navigation before it finishes drops it.
    bool openTypedText(const std::string& text, std::function<void(const Location&)> revealFile);
    void setCaptureViewport(std::function<BrowseViewport()> callback);
    void setViewDefaults(ViewMode mode, int iconSize);
    // The view mode of folders without their own; the current folder keeps its own mode if it has one.
    void setDefaultViewMode(ViewMode mode) {
      m_defaults.mode = mode;
      m_viewport.mode = mode;
      if (!m_history.empty()) {
        m_history[m_historyIndex].viewport.mode = mode;
      }
      if (m_restoredViewport) {
        m_restoredViewport->mode = mode;
      }
      applyFolderView(true);
    }
    ViewMode defaultViewMode() const { return m_defaults.mode; }
    // The sort of folders without their own; setting it re-sorts the current folder unless that has its own.
    void setDefaultSort(SortOptions sort);
    const SortOptions& defaultSort() const { return m_defaultSort; }
    // Recent's sort when it has none of its own: last used first until changed, and kept apart from the default.
    void setRecentSort(SortOptions sort);
    const SortOptions& recentSort() const { return m_recentSort; }
    // Per-folder settings looked up on every visit; nullptr or a disabled service means the defaults everywhere.
    // The service must outlive this controller.
    void setFolderViews(const FolderViewService* views) { m_folderViews = views; }
    const FolderViewService* folderViews() const { return m_folderViews; }
    // The current folder's own settings: nullopt while per-folder views are off.
    std::optional<FolderView> folderView() const;
    // Applies the current folder's sort and, outside column view, its view mode to the visit after the service or
    // the defaults changed.
    void reapplyFolderView();
    void setDefaultIconSize(int size) {
      m_defaults.iconSize = size;
      m_restoring = false;
      m_restoredViewport.reset();
    }
    const BrowseViewport& viewport() const { return m_viewport; }
    std::uint64_t visitSerial() const { return m_visitSerial; }
    [[nodiscard]] std::optional<BrowseViewport> takeRestoredViewport();
    void duplicateFrom(BrowserController& source);
    void home();
    bool back();
    bool forward();
    bool up();
    void refresh();
    bool monitored() const { return m_session.monitored(); }
    bool hasUnmonitoredNative() const;
    void setPollingActive(bool active);
    void setUpdatesDeferred(bool deferred);
    void setVisibleEntries(std::vector<EntryId> ids);
    // Notifies this controller (and its expanded tree or recursive search) that matching locations mutated.
    void notifyLocationsChanged(
        const std::function<LocationImpact(const Location&, const DirectorySession&, bool recursive)>& impact,
        bool visible, bool metadataOnly = false, bool includeMonitored = false
    );
    void refreshIfStale();
    // Rechecks local symlink targets in the current folder and expanded tree branches after mounts change.
    void recheckLinks();
    MountInteraction* mountInteraction() const;
    void stop();
    void toggleHidden();
    void setShowBackups(bool showBackups);
    // Current-folder filtering projects the live listing; recursive search traverses descendants.
    void setSearchRecursive(bool recursive);
    bool searchRecursive() const { return m_searchRecursive; }
    // Programmatic/history changes apply immediately; recursive editor changes use the trailing debounce.
    void setSearchQuery(std::string text);
    void editSearchQuery(std::string text);
    void submitSearchQuery();
    void setSearchComposing(bool composing);
    void setSearchOrderHeld(bool held);
    bool searchPending() const { return m_searchPending; }
    void activate(EntryId id);
    // Returns true when the callback was deferred. Retired browsing contexts discard it.
    bool whenMetadataReady(std::vector<EntryId> ids, std::function<void()> callback, std::uint8_t details = 0);
    void setExpandableFolders(bool enabled);
    void releaseLocation(const Location& root);
    bool expandableFolders() const { return m_tree != nullptr; }
    bool treeLoading() const;
    bool toggleFolder(EntryId id);
    bool treeKey(bool expand);
    TreeRowInfo treeRow(EntryId id) const;

    FolderMeasures& folderMeasures() { return *m_folderMeasures; }
    const FolderMeasures& folderMeasures() const { return *m_folderMeasures; }

    std::uint64_t contextSerial() const { return m_contextSerial; }
    bool canBack() const;
    bool canForward() const;
    bool canUp() const;
    // The visited folders up to the current one, oldest first.
    std::vector<Location> visitedLocations() const;
    const std::string& message() const { return m_message; }
    const std::string& searchQuery() const { return m_query; }
    std::size_t skippedSearchFolders() const { return m_searchActive ? m_search.skippedFolders() : 0; }
    DirectoryModel& model() { return m_model; }
    const DirectoryModel& model() const { return m_model; }

  private:
    struct ActivationState;
    std::shared_ptr<ActivationState> m_activation;
    guint m_groupDateTimer = 0;
    void advanceContext();
    void sessionChanged();
    void mountLocation(const Location& location, bool mountable = false);
    void activateMountable(const Location& location);
    std::unique_ptr<LocationMount> m_mount;
    bool m_mountAttempted = false;
    void notify() const;
    void publish(DirectorySnapshot snapshot);
    void showMessage(std::string message);
    std::optional<Location> resolveText(const std::string& text);
    void cancelSearchTimeout();
    void scheduleSearch();
    void startSearch();
    void publishPendingSearch();
    void applyQueryFilter();
    void updateMetadataPolicy();
    bool waitForVisitMetadata(std::function<void()> callback);
    bool m_updatingMetadata = false;
    bool m_restoreBulkMetadata = false;
    CancelToken m_duplicateToken;
    CancelToken m_locationToken;
    bool m_duplicateFactsPending = false;
    struct PendingMetadata {
      std::uint64_t context;
      std::vector<EntryId> ids;
      std::uint8_t details;
      std::function<void()> callback;
    };
    std::vector<PendingMetadata> m_pendingMetadata;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
    DirectorySession::MediaFactsCheck m_mediaFacts;
    DirectoryModel m_model;
    std::unique_ptr<FolderMeasures> m_folderMeasures; // Reads m_model.
    std::unique_ptr<DirectoryTree> m_tree;
    DirectorySession m_session;
    RecursiveSearch m_search;
    std::string m_query;
    GSource* m_searchTimeout = nullptr;
    bool m_searchPending = false;
    bool m_searchComposing = false;
    bool m_searchActive = false;
    bool m_searchRecursive = true;
    bool m_pollingActive = false;
    bool m_updatesDeferred = false;
    bool m_stale = false;
    bool m_staleMetadata = false;
    std::vector<EntryId> m_visibleEntries;
    std::uint64_t m_revision = 0;
    std::uint64_t m_contextSerial = 0;
    struct Reference {
      std::string uri;
      FileIdentity identity;
    };
    struct Visit {
      Location location;
      std::string query;
      BrowseViewport viewport;
      std::vector<Reference> selected;
      std::optional<Reference> focus;
      std::optional<Reference> anchor;
      std::optional<Reference> first;
    };
    void saveVisit();
    void loadVisit();
    void applyFolderView(bool viewMode);
    std::optional<Reference> reference(std::optional<EntryId> id) const;
    std::vector<Visit> m_history;
    BrowseViewport m_defaults;
    // The sort of the current location when it has none of its own.
    const SortOptions& fallbackSort() const;
    SortOptions m_defaultSort;
    bool m_sortedForRecent = false;
    SortOptions m_recentSort{
        .field = SortField::Accessed, .descending = true, .directoriesFirst = false, .hiddenLast = false
    };
    const FolderViewService* m_folderViews = nullptr;
    BrowseViewport m_viewport;
    std::optional<BrowseViewport> m_restoredViewport;
    std::function<BrowseViewport()> m_captureViewport;
    std::uint64_t m_visitSerial = 0;
    bool m_restoring = false;
    bool m_publishing = false;
    bool m_switchingSources = false;
    std::size_t m_historyIndex = 0;
    std::string m_message;
    std::function<void()> m_changed;
    std::function<void(const Location&)> m_fileActivated;
  };
} // namespace luciole
