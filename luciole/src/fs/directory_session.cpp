#include "fs/directory_session.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/heap_trim.h"
#include "fs/native_listing.h"
#include "fs/network_listing.h"
#include "fs/session/catalogue_facts.h"
#include "fs/session/content_types.h"
#include "fs/session/entry_compare.h"
#include "fs/session/entry_decorator.h"
#include "fs/session/entry_ids.h"
#include "fs/session/folder_changes.h"
#include "fs/session/folder_enumeration.h"
#include "fs/session/folder_media.h"
#include "fs/session/folder_metadata.h"
#include "fs/session/folder_patch.h"
#include "fs/session/folder_polling.h"
#include "fs/system_mounts.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  constexpr std::size_t kIncrementalPublishMinEntries = 512;
  constexpr std::chrono::milliseconds kIncrementalInitialInterval{150};
  constexpr std::chrono::milliseconds kIncrementalMaxInterval{1000};
  // A scan that finishes after further changes is discarded, unless nothing was published for this long.
  constexpr std::chrono::seconds kChurnPublishInterval{1};
  // Publishing at least this many entries, or replacing that many, frees enough heap to return it to the system.
  constexpr std::size_t kHeapTrimEntries = 10'000;
} // namespace

struct luciole::DirectorySession::State final : FolderChangesHost,
                                                FolderMetadataHost,
                                                FolderEnumerationHost,
                                                FolderPollingHost,
                                                FolderPatchHost,
                                                ListingHost,
                                                CatalogueFactsHost,
                                                std::enable_shared_from_this<State> {
  const std::size_t entryLimit;
  bool catalogueEnabled = false;
  FileIconPool icons;
  struct Scan {
    // Also cancels `metadata` and `enumeration`.
    CancelToken cancel;
    Fd mount;
    std::shared_ptr<FolderMetadata> metadata;
    std::shared_ptr<FolderEnumeration> enumeration;
    std::vector<DirectoryEntry> entries;
    std::optional<BrowseCatalogue> catalogue;
    // Shared by every entry of the scan; each entry's location is this folder's child.
    std::shared_ptr<const Location> folder;
    std::string path; // Of a local folder; empty otherwise.
    bool local = false;
    bool network = false;
    bool silent = false;
    bool background = false;
    bool invalidateCatalogueFacts = false;
    bool matchByIdentity = false;
    std::optional<DirectoryStamp> stamp;
    bool enumerating = true;
    std::chrono::steady_clock::time_point lastIncrementalPublish = std::chrono::steady_clock::now();
    std::chrono::milliseconds incrementalInterval = kIncrementalInitialInterval;
    std::size_t incrementalPublishedCount = 0;
  };

  DirectorySnapshot snapshot;
  std::function<void()> changed;
  std::shared_ptr<Scan> scan;
  std::unique_ptr<NetworkListing> network;
  EntryIds ids;
  FolderChanges changes;
  bool haveListing = false;
  std::shared_ptr<CatalogueFacts> facts = std::make_shared<CatalogueFacts>(*this, *this);
  std::shared_ptr<ContentTypes> contentTypes = std::make_shared<ContentTypes>(*this);
  std::shared_ptr<EntryDecorator> decorator;
  std::shared_ptr<FolderMedia> media;
  bool entriesAccessInvalidated = false;
  // On a network filesystem or an automount, where local monitors miss changes.
  bool networkFs = false;
  FolderPatch patch{*this, *this};
  FolderPolling polling;
  std::chrono::steady_clock::time_point scanStarted;
  std::chrono::steady_clock::time_point lastPublished;

  State(std::size_t limit, IdResolver resolveId, LinkTargetCheck linksToDirectory, MediaFactsCheck mediaFacts)
      : entryLimit(limit), ids(std::move(resolveId)), changes(*this, *this, ids),
        decorator(std::make_shared<EntryDecorator>(*this, std::move(linksToDirectory))),
        media(std::make_shared<FolderMedia>(*this, std::move(mediaFacts))), polling(*this, *this, limit) {}
  ~State() { stop(); }

  bool monitored() const { return changes.monitorActive() && !networkFs; }
  bool scanning() const override { return scan && scan->enumerating; }
  bool scanned() const override { return scan && !scan->enumerating; }

  bool needsProbe() const {
    if (!snapshot.location || network || snapshot.location->isAdmin() || snapshot.location->isNetworkDiscovery()) {
      return false;
    }
    return !monitored();
  }

  std::shared_ptr<void> pollingOwner() override { return shared_from_this(); }
  bool listingIdle() const override {
    return snapshot.status == DirectoryStatus::Ready && !scanning() && !patch.running();
  }
  bool pollable() const override {
    return !changes.frozen() && !changes.monitorPending() && needsProbe() && listingIdle();
  }
  const std::deque<std::size_t>& recentRows() const override { return facts->recent(); }
  void rescan(bool invalidateFacts) override { begin(true, invalidateFacts); }

  void notifyProbeActivity() const { FolderProbe::notifyActivity(*snapshot.location); }

  const DirectorySnapshot& listing() const override { return snapshot; }
  std::optional<std::size_t> findRow(std::string_view name) const override {
    const auto row = ids.findRow(name);
    return row && *row < snapshot.entries.size() ? row : std::nullopt;
  }
  SharedFileIcon typeIcon(const DirectoryEntry& entry) override {
    if (entry.symlink && entry.linksToDirectory) {
      return localFolderIcon();
    }
    const auto type = entry.symlink         ? G_FILE_TYPE_SYMBOLIC_LINK
        : entry.type == FileType::Directory ? G_FILE_TYPE_DIRECTORY
                                            : G_FILE_TYPE_REGULAR;
    return icons.getLocal(
        entry.name.c_str(), type, entry.contentType ? entry.contentType->c_str() : nullptr, *scan->folder
    );
  }
  void publishRows(DirectoryEntries entries) override {
    snapshot.entries = std::move(entries);
    ids.rebase(snapshot.entries);
    notify();
  }
  void publishContentTypes(DirectoryEntries entries, bool pending) override {
    snapshot.contentTypesPending = pending;
    publishRows(std::move(entries));
  }
  bool rowsFrozen() const override { return changes.frozen(); }
  void refreshWhenUnfrozen(bool invalidateFacts) override { changes.defer(invalidateFacts); }

  std::optional<Source> factsSource() const override {
    if (!scanned() || changes.dirty()) {
      return std::nullopt;
    }
    return Source{.folder = scan->folder, .network = scan->network};
  }
  void completeRow(DirectoryEntry& entry) const override {
    media->retain(entry);
    decorator->applyIcon(entry);
  }
  void publishFacts(DirectoryEntries entries) override {
    const auto self = shared_from_this();
    const auto current = scan;
    publishRows(std::move(entries));
    // The observer may have navigated away.
    if (scan == current) {
      media->prepare();
    }
  }
  void catalogueOutdated(const CatalogueValidation& validation, bool forced) override {
    if (changes.frozen()) {
      if (validation.parentChanged) {
        changes.markDirty();
      }
      changes.defer(forced);
      return;
    }
    if (validation.parentChanged) {
      ids.clear();
    } else {
      for (const auto index : validation.changed) {
        ids.forget(snapshot.entries.brief(index).name);
      }
    }
    begin();
  }

  void applyDeferredUpdates() {
    const auto deferred = changes.takeDeferred();
    if (changes.dirty()) {
      if (!scanning()) {
        rescanDue();
      }
      return;
    }
    if (deferred.refresh) {
      if (scanning()) {
        changes.markDirty();
      } else if (snapshot.status == DirectoryStatus::Ready) {
        rescan(deferred.invalidateFacts);
      } else if (snapshot.status == DirectoryStatus::Error) {
        begin(false);
      }
      return;
    }
    facts->resumeRefresh();
    polling.sync();
  }

  void notify() const {
    // A callback may replace itself, navigate, cancel, or destroy its session.
    const auto callback = changed;
    if (callback) {
      callback();
    }
  }

  void requestFacts(std::size_t index, std::uint64_t id, std::uint8_t details) {
    if ((details & EntryDetails::Media) != 0) {
      // The media pipeline handles churn and rescans itself; only fact queries stay gated below. A media-only
      // request still falls through so catalogue rows queue the base facts the probe needs.
      if (index < snapshot.entries.size() && snapshot.entries.brief(index).id == id) {
        media->request(index, id);
      }
      details = static_cast<std::uint8_t>(details & ~EntryDetails::Media);
    }
    facts->request(index, id, details);
  }

  void stopScan(bool preserveFacts = false) {
    patch.cancel();
    // Row indices still refer to the published catalogue until a different listing replaces it.
    facts->stop(preserveFacts);
    contentTypes->stop();
    decorator->stop();
    // Media requests and probes intentionally survive: a rescan keeps the location, and pending cells must not
    // wait on a pipeline a churn cycle wiped. stop() ends them.
    if (scan) {
      scan->cancel.cancel();
      scan.reset();
    }
    changes.clear();
  }

  void stop() {
    if (network) {
      network->setChangedCallback({});
      network.reset();
    }
    polling.stop();
    stopScan();
    ids.forgetUnannounced();
    haveListing = false;
    media->stop();
    changes.stopMonitor();
  }

  void invalidateMetadata(bool loading) {
    snapshot.metadata = {};
    snapshot.metadataLoading = loading;
    snapshot.accessError.reset();
    snapshot.filesystemError.reset();
    if (!entriesAccessInvalidated && !snapshot.entries.empty()) {
      if (snapshot.entries.isCatalogue()) {
        snapshot.entries = snapshot.entries.withoutFacts();
      } else {
        std::vector<DirectoryEntry> entries(snapshot.entries.begin(), snapshot.entries.end());
        for (auto& entry : entries) {
          entry.access = {};
        }
        snapshot.entries = std::move(entries);
      }
      ids.rebase(snapshot.entries);
      entriesAccessInvalidated = true;
    }
  }

  void publishMetadata() {
    snapshot.metadata = scan->metadata->facts();
    snapshot.metadataLoading = scan->metadata->pending();
    snapshot.accessError = scan->metadata->accessError();
    snapshot.filesystemError = scan->metadata->filesystemError();
  }

  // Native listings capture their baseline stamp via statx (same syscall as probes) so mixed-precision FUSE drivers
  // never produce a one-time GIO-vs-statx mismatch.
  void folderStamped(DirectoryStamp stamp) override {
    if (scan->local && scan->stamp) {
      return;
    }
    scan->stamp = std::move(stamp);
    if (!scan->enumerating) {
      polling.listed(scan->stamp);
    }
  }

  void folderMetadataRead() override {
    const auto self = shared_from_this();
    if (!changes.dirty() && !scan->enumerating && snapshot.status == DirectoryStatus::Ready) {
      if (scan->silent) {
        if (scan->metadata->pending()) {
          return;
        }
        if (snapshot.metadata == scan->metadata->facts()
            && snapshot.accessError == scan->metadata->accessError()
            && snapshot.filesystemError == scan->metadata->filesystemError()
            && !snapshot.metadataLoading) {
          return;
        }
      }
      publishMetadata();
      notify();
    }
  }

  void rescanDue() override {
    const auto self = shared_from_this();
    begin(snapshot.status == DirectoryStatus::Ready, true, true);
  }

  void writtenDue() override {
    if (patch.running()) {
      return; // patched() schedules the waiting names.
    }
    // Writes also change the free space, which a rescan would have refreshed.
    scan->metadata->refreshFilesystem();
    patchChildren(changes.takeWritten(), true);
  }

  void accessChanged(bool child) override {
    if (snapshot.metadataLoading) {
      return;
    }
    const auto self = shared_from_this();
    // A child's permissions can change without affecting the mount's lock badges.
    const auto readOnly = snapshot.metadata.filesystem.readOnly;
    invalidateMetadata(true);
    if (child) {
      snapshot.metadata.filesystem.readOnly = readOnly;
    }
    notify();
  }

  void monitorAttached(std::optional<FileError> error) override {
    const auto self = shared_from_this();
    if (error) {
      snapshot.monitorError = std::move(error);
      polling.sync();
    }
    notify();
  }

  void watch() {
    if (auto error = changes.startMonitor(*snapshot.location)) {
      snapshot.monitorError = std::move(error);
    }
  }

  void publishNetwork() {
    if (!network) {
      return;
    }
    const auto& fresh = network->snapshot();
    auto entries = fresh.entries;
    if (entryLimit && entries.size() > entryLimit) {
      entries.resize(entryLimit);
    }
    ids.assign(entries, false);
    snapshot.entries = std::move(entries);
    ids.index(snapshot.entries);
    snapshot.status = fresh.loading ? DirectoryStatus::Loading : DirectoryStatus::Ready;
    snapshot.monitorError = fresh.warning;
    snapshot.incrementalResults = true;
    notify();
  }
  void openNetwork() {
    ++snapshot.generation;
    snapshot.status = DirectoryStatus::Loading;
    snapshot.error.reset();
    snapshot.metadataLoading = false;
    snapshot.contentTypesPending = false;
    snapshot.accessError.reset();
    snapshot.filesystemError.reset();
    snapshot.metadata = {
        .access = {.read = true, .write = false, .execute = true, .rename = false, .trash = false, .remove = false},
        .filesystem = {.readOnly = true, .remote = true, .type = "network"}
    };
    network = std::make_unique<NetworkListing>();
    network->setChangedCallback([weak = weak_from_this()] {
      if (const auto state = weak.lock()) {
        state->publishNetwork();
      }
    });
    network->start();
  }

  void begin(bool silent = false, bool invalidateCatalogueFacts = false, bool fromMonitor = false) {
    if (snapshot.location == Location::network()) {
      openNetwork();
      return;
    }
    snapshot.incrementalResults = false;
    polling.stop();
    stopScan(silent);
    ids.beginScan();
    scanStarted = std::chrono::steady_clock::now();
    if (!silent) {
      ++snapshot.generation;
      snapshot.status = DirectoryStatus::Loading;
      snapshot.contentTypesPending = false;
      snapshot.error.reset();
      invalidateMetadata(true);
    }
    scan = std::make_shared<Scan>();
    scan->silent = silent;
    scan->background = silent || fromMonitor;
    scan->invalidateCatalogueFacts = invalidateCatalogueFacts;
    scan->matchByIdentity = !monitored();
    scan->folder = std::make_shared<const Location>(*snapshot.location);
    const auto file = gioFile(*scan->folder);
    const bool native = g_file_is_native(file.get()) != FALSE && g_file_has_uri_scheme(file.get(), "file") != FALSE;
    const GString localPath(native ? g_file_get_path(file.get()) : nullptr);
    scan->local = localPath != nullptr;
    scan->metadata = std::make_shared<FolderMetadata>(*this, scan->folder, scan->local, scan->cancel);
    scan->path = localPath ? localPath.get() : "";
    icons.setLocalFolder(localPath.get());
    contentTypes->begin(scan->path);
    decorator->begin(scan->path);
    if (scan->local) {
      runJob<OpenedSystemMount>(
          scan->cancel,
          [location = *snapshot.location, token = scan->cancel] { return openSystemMountWithConfig(location, token); },
          [weak = weak_from_this(), pending = scan](JobResult<OpenedSystemMount> result) {
            const auto state = weak.lock();
            if (!state || pending->cancel.cancelled()) {
              return;
            }
            if (!result) {
              state->complete(result.error());
              return;
            }
            pending->mount = std::move(result->root);
            if (state->polling.prepared(pending->mount.valid(), std::move(result->configuration))) {
              state->networkFs = true;
              pending->matchByIdentity = true;
              state->changes.stopMonitor();
              state->snapshot.monitorError =
                  FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.network-refresh")};
            } else if (!state->changes.monitorActive() && !state->polling.policy().skipLocalMonitor) {
              state->watch();
            }
            pending->metadata->query();
            state->listNatively();
          }
      );
    } else {
      if (!changes.monitorActive()) {
        watch();
      }
      // Each administrator request can authorize separately, so listing must succeed before metadata starts.
      if (!scan->folder->isAdmin()) {
        scan->metadata->query();
      }
      enumerate();
    }
    if (!silent) {
      notify();
    }
  }

  // Shows the rows a slow first GIO listing has read so far, at growing intervals.
  void publishIncrementalBatch() {
    const auto now = std::chrono::steady_clock::now();
    if (scan->background
        || haveListing
        || scan->entries.size() - scan->incrementalPublishedCount < kIncrementalPublishMinEntries
        || now - scan->lastIncrementalPublish < scan->incrementalInterval) {
      return;
    }
    DirectoryEntries batch(
        std::vector<DirectoryEntry>(
            scan->entries.begin() + static_cast<std::ptrdiff_t>(scan->incrementalPublishedCount), scan->entries.end()
        )
    );
    scan->incrementalPublishedCount = scan->entries.size();
    scan->lastIncrementalPublish = now;
    scan->incrementalInterval = std::min(scan->incrementalInterval * 2, kIncrementalMaxInterval);
    snapshot.entries = snapshot.incrementalResults ? DirectoryEntries::concatenate({snapshot.entries, std::move(batch)})
                                                   : std::move(batch);
    snapshot.incrementalResults = true;
    notify();
  }

  // Local folders: readdir and statx on a worker, published in one step.
  void listNatively() {
    runJob<NativeListing>(
        scan->cancel,
        [path = scan->path, limit = entryLimit, catalogue = catalogueEnabled && !ids.resolved(), token = scan->cancel] {
          return listNativeFolder(path, limit, gioCancellable(token), catalogue);
        },
        [weak = weak_from_this(), token = scan->cancel](JobResult<NativeListing> result) {
          const auto state = weak.lock();
          if (!state || token.cancelled()) {
            return;
          }
          if (result) {
            state->listed(std::move(*result));
          } else {
            state->complete(std::move(result.error()));
          }
        }
    );
  }

  void listed(NativeListing listing) {
    const auto& policy = polling.policy();
    scan->network = listing.network || (policy.networkCheck && policy.networkCheck(scan->path));
    networkFs = scan->network || polling.automount();
    if (networkFs) {
      scan->matchByIdentity = true;
    }
    if (scan->background && policy.backgroundScanErrorOverride) {
      if (auto forced = policy.backgroundScanErrorOverride()) {
        complete(std::move(forced));
        return;
      }
    }
    if (listing.folderStamp) {
      scan->stamp = listing.folderStamp;
    }
    if (listing.folderIdentity) {
      polling.identified(*listing.folderIdentity);
    }
    if (listing.unsupported) {
      enumerate();
      return;
    }
    if (listing.catalogue) {
      ids.assign(*listing.catalogue, scan->matchByIdentity);
      scan->catalogue = std::move(listing.catalogue);
    }
    ids.assign(listing.entries, scan->matchByIdentity);
    contentTypes->collect(listing);
    scan->entries = std::move(listing.entries);
    // The listing never follows links.
    if (scan->catalogue) {
      decorator->collectLinks(*scan->catalogue);
    } else {
      decorator->collectLinks(scan->entries);
    }
    const auto listedScan = scan;
    const bool accepted = listing.limited
        ? complete(FileError{FileErrorKind::Unsupported, i18n::tr("location.listing.tree-limit")})
        : complete(std::nullopt);
    if (!accepted || scan != listedScan || snapshot.error) {
      return;
    }
    // An unchanged listing may have interrupted an unfinished content or link pass.
    contentTypes->sniff();
    decorator->checkLinks();
  }

  void enumerate() {
    scan->enumeration = std::make_shared<FolderEnumeration>(
        *this, icons,
        FolderEnumeration::Folder{.location = scan->folder, .local = scan->local, .network = scan->network}, entryLimit,
        scan->cancel
    );
    scan->enumeration->start();
  }

  void append(std::vector<DirectoryEntry> entries) {
    ids.assignBatch(entries, scan->matchByIdentity);
    for (auto& entry : entries) {
      media->retain(entry);
      scan->entries.push_back(std::move(entry));
    }
  }

  void entriesRead(std::vector<DirectoryEntry> entries) override {
    const auto self = shared_from_this();
    append(std::move(entries));
    publishIncrementalBatch();
  }

  void enumerationEnded(std::vector<DirectoryEntry> lastEntries, std::optional<FileError> error) override {
    const auto self = shared_from_this();
    append(std::move(lastEntries));
    complete(std::move(error));
  }

  // Reads these children again, in place when they only changed facts.
  void patchChildren(std::vector<std::string> names, bool invalidateFacts) override {
    if (!scan || !listingIdle() || names.empty()) {
      return;
    }
    if (snapshot.entries.isCatalogue()) {
      if (!invalidateFacts || !facts->refresh(names, scan->network)) {
        rescan(invalidateFacts);
      }
      return;
    }
    polling.stop();
    patch.start(std::move(names), invalidateFacts);
  }

  Folder patchedFolder() const override {
    return {
        .location = scan->folder,
        .localPath = scan->path,
        .network = scan->network,
        .automount = polling.automount(),
        .automountConfig = polling.automount() ? polling.automountConfig() : std::nullopt,
        .automountMountedCheck = polling.automount() ? polling.policy().automountMountedCheck : nullptr
    };
  }
  bool identifyPatched(DirectoryEntry& entry, const DirectoryEntry& previous) const override {
    return ids.assignPatched(entry, previous, !monitored());
  }
  void patchUnmounted() override { polling.unmounted(); }
  void patched(std::optional<DirectoryEntries> entries) override {
    const auto self = shared_from_this();
    if (entries) {
      const auto now = std::chrono::steady_clock::now();
      ++snapshot.generation;
      lastPublished = now;
      polling.markChecked(now);
      entriesAccessInvalidated = false;
      snapshot.entries = std::move(*entries);
      ids.index(snapshot.entries);
      const auto currentScan = scan;
      notify();
      if (scan != currentScan) {
        return;
      }
    }
    if (changes.waiting()) {
      changes.schedule();
    } else {
      polling.sync();
    }
  }

  bool complete(std::optional<FileError> error) {
    const auto now = std::chrono::steady_clock::now();
    changes.setScanDuration(std::chrono::duration_cast<std::chrono::milliseconds>(now - scanStarted));
    polling.markChecked(now);
    scan->enumerating = false;
    scan->enumeration.reset();
    scan->mount = {};
    if (changes.frozen() && scan->background && !error) {
      scan->metadata->abandon();
      refreshWhenUnfrozen(scan->invalidateCatalogueFacts);
      if (!scan->silent) {
        changes.markDirty();
      }
      return false;
    }
    const bool churned = changes.dirty();
    if (churned && now - lastPublished < kChurnPublishInterval) {
      stopScan(scan->silent);
      changes.schedule();
      return false;
    }
    // Without active polling, retry once before surfacing the error (testUnpolledReadRecovery). Deferred updates
    // retry when they resume (testAutomountPatchAndRetry).
    const bool retryOnProbe = polling.canProbe();
    if (scan->silent
        && error
        && snapshot.status == DirectoryStatus::Ready
        && (needsProbe() || monitored())
        && (retryOnProbe || changes.frozen() || polling.scanErrors() == 0)
        && (error->kind == FileErrorKind::Unavailable
            || error->kind == FileErrorKind::NotMounted
            || error->kind == FileErrorKind::Other)) {
      // Keep the last good listing and its metadata together, even if a late GIO reply arrives.
      scan->metadata->abandon();
      polling.scanFailed();
      if (churned || !retryOnProbe) {
        changes.schedule();
      } else {
        polling.sync();
      }
      return false;
    }
    // A folder that keeps changing still publishes its latest complete scan at that interval, then rescans.
    if (churned) {
      if (scan->catalogue) {
        ids.reconcile(*scan->catalogue);
      } else {
        ids.reconcile(scan->entries);
      }
    }
    // Local GIO enumeration needs the same custom icons as the native listing.
    if (scan->local && !scan->network) {
      if (scan->catalogue) {
        decorator->collectFolders(*scan->catalogue);
      } else {
        decorator->collectFolders(scan->entries);
      }
    }
    for (auto& entry : scan->entries) {
      media->retain(entry);
    }
    auto nextEntries =
        scan->catalogue ? DirectoryEntries(std::move(*scan->catalogue)) : DirectoryEntries(std::move(scan->entries));
    // Native entries already carry the known link kinds; a catalogue keeps them in an overlay.
    if (nextEntries.isCatalogue() && !decorator->directoryLinks().empty()) {
      nextEntries = nextEntries.withDirectoryLinks(decorator->directoryLinks());
    }
    if (!error) {
      polling.scanSucceeded();
    }
    if (scan->silent
        && !error
        && !churned
        && snapshot.status == DirectoryStatus::Ready
        && sameListing(snapshot.entries, nextEntries)) {
      // The listing settles every earlier event, so names that came and went need no record.
      ids.index(snapshot.entries);
      entriesAccessInvalidated = false;
      const auto currentScan = scan;
      lastPublished = now;
      if (scan->invalidateCatalogueFacts && snapshot.entries.isCatalogue() && !facts->recent().empty()) {
        facts->refreshAll();
      } else {
        facts->queue();
      }
      if (scan->invalidateCatalogueFacts && scan->local && !scan->network) {
        decorator->readIcons();
      }
      // Icons and metadata may publish, and the observer may navigate.
      if (scan == currentScan) {
        folderMetadataRead();
      }
      if (scan == currentScan) {
        polling.listed(scan->stamp);
      }
      return true;
    }
    if (scan->silent) {
      ++snapshot.generation;
    }
    lastPublished = now;
    const auto replaced = snapshot.entries.size();
    snapshot.entries = std::move(nextEntries);
    polling.namesChanged();
    const bool awaitAdditions = haveListing && changes.monitorActive() && !error;
    haveListing = !error;
    facts->clear();
    media->prune();
    snapshot.contentTypesPending = contentTypes->published() && !error;
    const bool trim = std::max(replaced, snapshot.entries.size()) >= kHeapTrimEntries;
    entriesAccessInvalidated = false;
    ids.publish(snapshot.entries, awaitAdditions);
    snapshot.error = std::move(error);
    if (snapshot.location->isTrash() && snapshot.error && snapshot.error->kind == FileErrorKind::Unsupported) {
      snapshot.error->message = i18n::tr("location.listing.trash-unavailable");
    }
    snapshot.incrementalResults = false;
    snapshot.status = snapshot.error ? DirectoryStatus::Error : DirectoryStatus::Ready;
    if (snapshot.error) {
      scan->cancel.cancel();
      invalidateMetadata(false);
    } else {
      if (!scan->silent || !scan->metadata->pending()) {
        publishMetadata();
      }
      if (scan->folder->isAdmin()) {
        scan->metadata->query();
      }
    }
    notifyProbeActivity();
    const auto published = scan;
    // Requests for rows streamed while loading waited for this listing.
    media->queue();
    notify();
    if (trim) {
      scheduleHeapTrim();
    }
    // The observer may have navigated; only this scan's changes still need a rescan.
    if (scan == published) {
      if (churned) {
        changes.schedule();
      } else if (!snapshot.error) {
        polling.listed(scan->stamp);
      }
    }
    if (scan == published && !snapshot.error && scan->local) {
      decorator->readIcons();
    }
    return true;
  }
};

luciole::DirectorySession::DirectorySession(
    std::size_t entryLimit, IdResolver resolveId, LinkTargetCheck linksToDirectory, MediaFactsCheck mediaFacts
)
    : m_state(
          std::make_shared<State>(
              entryLimit, std::move(resolveId),
              linksToDirectory ? std::move(linksToDirectory) : LinkTargetCheck(luciole::linksToDirectory),
              std::move(mediaFacts)
          )
      ) {}

luciole::DirectorySession::~DirectorySession() {
  m_state->changed = {};
  m_state->stop();
}

void luciole::DirectorySession::open(const Location& location) {
  const auto state = m_state;
  state->stop();
  state->ids.clear();
  state->decorator->forget();
  state->networkFs = false;
  (void)state->changes.takeDeferred();
  state->polling.reset();
  state->media->forget();
  state->snapshot.location = location;
  state->snapshot.entries = {};
  state->entriesAccessInvalidated = false;
  state->snapshot.monitorError.reset();
  state->begin();
}

void luciole::DirectorySession::refresh() {
  const auto state = m_state;
  if (state->network) {
    ++state->snapshot.generation;
    state->network->refresh();
    return;
  }
  if (state->snapshot.location) {
    if (!state->changes.monitorActive()) {
      state->snapshot.monitorError.reset();
    }
    (void)state->changes.takeDeferred();
    state->polling.forgetScanErrors();
    state->notifyProbeActivity();
    state->begin();
  }
}

void luciole::DirectorySession::revalidate(bool invalidateCatalogueFacts) {
  const auto state = m_state;
  if (state->network) {
    state->network->refresh();
    return;
  }
  if (!state->snapshot.location) {
    return;
  }
  state->notifyProbeActivity();
  if (state->changes.frozen()) {
    state->changes.defer(invalidateCatalogueFacts);
    return;
  }
  if (state->scanning()) {
    state->changes.markDirty();
    return;
  }
  if (state->snapshot.status == DirectoryStatus::Ready) {
    state->begin(true, invalidateCatalogueFacts);
  } else if (state->snapshot.status == DirectoryStatus::Error) {
    state->begin(false);
  }
}

void luciole::DirectorySession::recheckLinks() {
  const auto state = m_state;
  if (state->network
      || state->snapshot.status != DirectoryStatus::Ready
      || !state->scanned()
      || !state->decorator->hasLinks()) {
    return;
  }
  if (state->changes.frozen()) {
    state->changes.defer(false);
    return;
  }
  state->decorator->checkLinks();
}

void luciole::DirectorySession::revalidateChildren(std::vector<std::string> names, bool invalidateMetadata) {
  const auto state = m_state;
  if (state->network || !state->snapshot.location) {
    revalidate(invalidateMetadata);
    return;
  }
  std::vector<std::string> unique;
  std::unordered_set<std::string> seen;
  for (auto& name : names) {
    if (name.empty() || name == "." || name == ".." || name == ".hidden" || name.contains('/')) {
      revalidate(invalidateMetadata);
      return;
    }
    if (seen.insert(name).second) {
      unique.push_back(std::move(name));
    }
  }
  if (unique.empty()) {
    return;
  }
  state->notifyProbeActivity();
  if (state->changes.frozen()) {
    state->changes.defer(invalidateMetadata);
    return;
  }
  if (unique.size() > FolderPatch::kMaxChildren
      || !state->listingIdle()
      || state->changes.dirty()
      || (state->entryLimit > 0 && state->snapshot.entries.size() >= state->entryLimit)
      || state->snapshot.location->isRecent()
      || state->snapshot.location->isAdmin()
      || state->snapshot.location->isNetworkDiscovery()) {
    revalidate(invalidateMetadata);
    return;
  }
  state->patchChildren(std::move(unique), invalidateMetadata);
}

bool luciole::DirectorySession::monitored() const { return m_state->monitored(); }

bool luciole::DirectorySession::automount() const { return m_state->polling.automount(); }

std::optional<luciole::FolderIdentity> luciole::DirectorySession::folderIdentity() const {
  return m_state->polling.identity();
}

void luciole::DirectorySession::setPollingActive(bool active) { m_state->polling.setActive(active); }

void luciole::DirectorySession::setUpdatesDeferred(bool deferred) {
  const auto state = m_state;
  if (state->changes.frozen() == deferred) {
    return;
  }
  state->changes.setFrozen(deferred);
  if (deferred) {
    state->polling.stop();
  } else {
    state->applyDeferredUpdates();
  }
}

void luciole::DirectorySession::setVisibleEntries(std::vector<std::uint64_t> ids) {
  m_state->polling.setVisible(std::move(ids));
}

void luciole::DirectorySession::setProbePolicy(ProbePolicy policy) { m_state->polling.setPolicy(std::move(policy)); }

void luciole::DirectorySession::cancel() {
  const auto state = m_state;
  state->stop();
  state->ids.clear();
  ++state->snapshot.generation;
  state->snapshot.status = DirectoryStatus::Cancelled;
  state->snapshot.contentTypesPending = false;
  state->snapshot.error.reset();
  state->invalidateMetadata(false);
  state->notify();
}

void luciole::DirectorySession::setChangedCallback(std::function<void()> callback) {
  m_state->changed = std::move(callback);
}

const luciole::DirectorySnapshot& luciole::DirectorySession::snapshot() const { return m_state->snapshot; }

void luciole::DirectorySession::setCatalogueEnabled(bool enabled) {
  const auto state = m_state;
  if (state->catalogueEnabled == enabled) {
    return;
  }
  state->catalogueEnabled = enabled;
  if (state->network) {
    return;
  }
  if (state->snapshot.status == DirectoryStatus::Ready
      && !state->snapshot.entries.isCatalogue()
      && state->snapshot.entries.size() <= 512) {
    return;
  }
  if (state->snapshot.location) {
    state->begin();
  }
}

void luciole::DirectorySession::requestMetadata(std::size_t index, std::uint64_t id, std::uint8_t details) {
  m_state->requestFacts(index, id, details);
}

luciole::DirectorySnapshot luciole::DirectorySession::withSearchMedia(DirectorySnapshot search) const {
  return m_state->media->annotate(std::move(search));
}
