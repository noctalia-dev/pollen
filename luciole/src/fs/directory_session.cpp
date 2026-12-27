#include "fs/directory_session.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/heap_trim.h"
#include "fs/native_listing.h"
#include "fs/network_listing.h"
#include "fs/probe/folder_probe.h"
#include "fs/session/catalogue_facts.h"
#include "fs/session/content_types.h"
#include "fs/session/entry_decorator.h"
#include "fs/session/entry_reader.h"
#include "fs/session/folder_media.h"
#include "fs/session/folder_monitor.h"
#include "fs/session/folder_patch.h"
#include "fs/session/name_ids.h"
#include "fs/system_mounts.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  constexpr const char* kFolderMetadataAttributes = G_FILE_ATTRIBUTE_ACCESS_CAN_READ
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE "," G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_TIME_MODIFIED
      ",time::modified-nsec," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
      "," G_FILE_ATTRIBUTE_UNIX_INODE "," G_FILE_ATTRIBUTE_UNIX_NLINK;
  constexpr const char* kFilesystemAttributes = G_FILE_ATTRIBUTE_FILESYSTEM_READONLY
      "," G_FILE_ATTRIBUTE_FILESYSTEM_REMOTE "," G_FILE_ATTRIBUTE_FILESYSTEM_TYPE "," G_FILE_ATTRIBUTE_FILESYSTEM_FREE;
  constexpr int kBatchSize = 64;
  // Delay between a change notification and its rescan; slow scans extend it up to the maximum.
  constexpr std::chrono::milliseconds kMonitorDelay{80};
  // Collects writes to existing files in large folders before patching their rows.
  constexpr std::chrono::milliseconds kMonitorWriteDelay{400};
  constexpr std::chrono::milliseconds kMaxMonitorDelay{2000};
  constexpr std::size_t kLargeDirPatchThreshold = 512;
  constexpr std::size_t kIncrementalPublishMinEntries = 512;
  constexpr std::chrono::milliseconds kIncrementalInitialInterval{150};
  constexpr std::chrono::milliseconds kIncrementalMaxInterval{1000};
  // A scan that finishes after further changes is discarded, unless nothing was published for this long.
  constexpr std::chrono::seconds kChurnPublishInterval{1};
  // Publishing at least this many entries, or replacing that many, frees enough heap to return it to the system.
  constexpr std::size_t kHeapTrimEntries = 10'000;
  // Bounds incremental single-entry patching and visible-child in-place edit probes.
  constexpr std::size_t kMaxIncrementalBatch = 32;
  constexpr std::size_t kMaxVisibleProbeEntries = 32;

  bool sameEntry(const luciole::DirectoryEntry& left, const luciole::DirectoryEntry& right) {
    return left.name == right.name
        && left.type == right.type
        && left.hidden == right.hidden
        && left.symlink == right.symlink
        && left.linksToDirectory == right.linksToDirectory
        && left.size == right.size
        && left.modifiedSeconds == right.modifiedSeconds
        && left.contentRevision == right.contentRevision
        && left.access == right.access
        && left.details == right.details
        && left.displayName() == right.displayName()
        && left.identity() == right.identity()
        && left.etag() == right.etag();
  }

  bool sameListing(const luciole::DirectoryEntries& a, const luciole::DirectoryEntries& b) {
    if (a.size() != b.size() || a.isCatalogue() != b.isCatalogue()) {
      return false;
    }
    if (a.isCatalogue()) {
      const auto& left = *a.catalogue();
      const auto& right = *b.catalogue();
      if (left.device != right.device || left.inode != right.inode || left.names != right.names) {
        return false;
      }
      for (std::size_t i = 0; i < left.items.size(); ++i) {
        const auto& li = left.items[i];
        const auto& ri = right.items[i];
        if (li.id != ri.id
            || li.offset != ri.offset
            || li.length != ri.length
            || li.type != ri.type
            || li.hidden != ri.hidden
            || li.symlink != ri.symlink
            || li.inodeHint != ri.inodeHint
            || a.brief(i).linksToDirectory != b.brief(i).linksToDirectory) {
          return false;
        }
      }
      return true;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
      if (a[i].id != b[i].id || !sameEntry(a[i], b[i])) {
        return false;
      }
    }
    return true;
  }

  void closeEnumerator(GFileEnumerator* enumerator) {
    if (enumerator == nullptr || g_file_enumerator_is_closed(enumerator)) {
      return;
    }
    g_file_enumerator_close_async(
        enumerator, G_PRIORITY_DEFAULT, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer) {
          g_file_enumerator_close_finish(G_FILE_ENUMERATOR(source), result, nullptr);
        },
        nullptr
    );
  }

} // namespace

struct luciole::DirectorySession::State final : FolderProbeHost,
                                                FolderMonitorHost,
                                                ListingHost,
                                                CatalogueFactsHost,
                                                std::enable_shared_from_this<State> {
  std::size_t entryLimit = 0;
  bool catalogueEnabled = false;
  FileIconPool icons;
  struct Scan {
    CancelToken preparation;
    Fd mount;
    GioPtr<GCancellable> cancellable{g_cancellable_new()};
    GioPtr<GFileEnumerator> enumerator;
    std::vector<DirectoryEntry> entries;
    std::optional<BrowseCatalogue> catalogue;
    GioPtr<GFile> parent;
    // Shared by every entry of the scan; each entry's location is this folder's child.
    std::shared_ptr<const Location> folder;
    std::string path; // Of a local folder; empty otherwise.
    // Identities of this scan's entries by name; the published entries replace State::identities, and this table
    // is dropped then.
    std::unordered_map<std::string, std::uint64_t> identities;
    bool local = false;
    bool network = false;
    bool silent = false;
    bool background = false;
    bool invalidateCatalogueFacts = false;
    bool matchByIdentity = false;
    std::optional<DirectoryStamp> stamp;
    DirectoryMetadata metadata;
    std::optional<FileError> accessError;
    std::optional<FileError> filesystemError;
    bool enumerating = true;
    bool accessPending = true;
    bool filesystemPending = true;
    std::chrono::steady_clock::time_point lastIncrementalPublish = std::chrono::steady_clock::now();
    std::chrono::milliseconds incrementalInterval = kIncrementalInitialInterval;
    std::size_t incrementalPublishedCount = 0;
    ~Scan() { closeEnumerator(enumerator.get()); }
  };

  struct Request {
    std::weak_ptr<State> state;
    std::shared_ptr<Scan> scan;
  };

  DirectorySnapshot snapshot;
  std::function<void()> changed;
  std::shared_ptr<Scan> scan;
  FolderMonitor monitor{*this};
  std::unique_ptr<NetworkListing> network;
  NameIds identities;
  // A refresh can discover a new entry before its first addition notification arrives.
  std::unordered_set<std::uint64_t> unannouncedIds;
  bool haveListing = false;
  std::uint64_t nextId = 1;
  IdResolver resolveId;
  std::shared_ptr<CatalogueFacts> facts = std::make_shared<CatalogueFacts>(*this, *this);
  std::shared_ptr<ContentTypes> contentTypes = std::make_shared<ContentTypes>(*this);
  std::shared_ptr<EntryDecorator> decorator;
  std::shared_ptr<FolderMedia> media;
  guint timer = 0;
  bool dirty = false;
  bool entriesAccessInvalidated = false;
  // Written files waiting for a patch; a full rescan requested by `dirty` covers them.
  std::unordered_set<std::string> monitorChangedChildren;
  bool monitorHasContentChange = false;
  bool networkFs = false;
  bool automount = false;
  bool sawUnmounted = false;
  bool remountOnUnmounted = false;
  std::uint8_t silentScanErrors = 0;
  std::optional<MountConfiguration> automountConfig;
  std::optional<FolderIdentity> folderIdentity;
  bool pollingActive = false;
  bool updatesDeferred = false;
  std::vector<std::uint64_t> visibleEntries;
  bool deferredRefresh = false;
  bool deferredInvalidateFacts = false;
  FolderPatch patch;
  std::optional<NameFingerprint> namesFingerprint;
  FolderProbe folderProbe;
  std::chrono::steady_clock::time_point scanStarted;
  std::chrono::steady_clock::time_point lastPublished;
  std::chrono::milliseconds lastScanDuration{0};

  State(LinkTargetCheck linksToDirectory, MediaFactsCheck mediaFacts)
      : decorator(std::make_shared<EntryDecorator>(*this, std::move(linksToDirectory))),
        media(std::make_shared<FolderMedia>(*this, std::move(mediaFacts))) {}
  ~State() { stop(); }

  bool monitored() const { return monitor.active() && !networkFs && !automount; }

  bool needsProbe() const {
    if (!snapshot.location || network || snapshot.location->isAdmin() || snapshot.location->isNetworkDiscovery()) {
      return false;
    }
    return !monitored();
  }

  bool hasProbeChildren() const override {
    if (snapshot.status != DirectoryStatus::Ready || snapshot.entries.empty()) {
      return false;
    }
    return !snapshot.entries.isCatalogue() || !visibleEntries.empty() || !facts->recent().empty();
  }

  bool canProbe() const override {
    return pollingActive
        && !updatesDeferred
        && !monitor.pending()
        && needsProbe()
        && snapshot.status == DirectoryStatus::Ready
        && (!scan || !scan->enumerating)
        && !patch.running();
  }

  FolderProbe& probe() override { return folderProbe; }
  const Location& probeLocation() const override { return *snapshot.location; }
  Target probeTarget() const override {
    return {
        .automount = automount,
        .mountConfig = automountConfig,
        .device = folderIdentity ? std::optional(folderIdentity->device) : std::nullopt,
        .scanErrors = silentScanErrors
    };
  }

  void syncProbe(bool kickImmediate = false) { folderProbe.sync(shared_from_this(), kickImmediate); }

  void notifyProbeActivity() const {
    if (snapshot.location) {
      FolderProbe::notifyActivity(*snapshot.location);
    }
  }

  void updateStamp(const DirectoryStamp& stamp) {
    folderProbe.updateStamp(stamp);
    syncProbe();
  }

  const NameFingerprint& currentNamesFingerprint() {
    if (!namesFingerprint) {
      namesFingerprint = computeNamesFingerprint(snapshot.entries);
    }
    return *namesFingerprint;
  }

  std::vector<std::string> probeChildNames() const override {
    std::vector<std::string> names;
    if (snapshot.status != DirectoryStatus::Ready || snapshot.entries.empty()) {
      return names;
    }
    std::unordered_set<std::string> seen;
    const auto addEntry = [&](const DirectoryEntry& entry) {
      if (names.size() >= kMaxVisibleProbeEntries || entry.name.empty()) {
        return;
      }
      if (seen.insert(entry.name).second) {
        names.push_back(entry.name);
      }
    };
    if (!visibleEntries.empty()) {
      std::unordered_set<std::uint64_t> wanted(visibleEntries.begin(), visibleEntries.end());
      for (std::size_t i = 0; i < snapshot.entries.size() && names.size() < kMaxVisibleProbeEntries; ++i) {
        if (wanted.contains(snapshot.entries.brief(i).id)) {
          if (const auto* known = snapshot.entries.known(i)) {
            addEntry(*known);
          }
        }
      }
      if (!names.empty()) {
        return names;
      }
    }
    if (snapshot.entries.isCatalogue()) {
      for (const auto index : facts->recent()) {
        if (names.size() >= kMaxVisibleProbeEntries) {
          break;
        }
        if (const auto* known = snapshot.entries.known(index)) {
          addEntry(*known);
        }
      }
      return names;
    }
    for (std::size_t i = 0; i < snapshot.entries.size() && names.size() < kMaxVisibleProbeEntries; ++i) {
      addEntry(snapshot.entries[i]);
    }
    return names;
  }

  const DirectorySnapshot& listing() const override { return snapshot; }
  std::optional<std::size_t> findRow(std::string_view name) const override {
    const auto row = identities.findIndex(name);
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
    identities.rebase(snapshot.entries);
    notify();
  }
  void publishContentTypes(DirectoryEntries entries, bool pending) override {
    snapshot.contentTypesPending = pending;
    publishRows(std::move(entries));
  }
  bool rowsFrozen() const override { return updatesDeferred; }
  void refreshWhenUnfrozen() override { deferredRefresh = true; }

  std::optional<Source> factsSource() const override {
    if (!scan || dirty || scan->enumerating) {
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
    if (updatesDeferred) {
      if (validation.parentChanged) {
        dirty = true;
      } else {
        deferredRefresh = true;
      }
      deferredInvalidateFacts = deferredInvalidateFacts || forced;
      return;
    }
    if (validation.parentChanged) {
      identities.clear();
    } else {
      for (const auto index : validation.changed) {
        identities.set(snapshot.entries.brief(index).name, std::nullopt);
      }
    }
    begin();
  }

  bool probeUnmounted() override {
    if (std::exchange(remountOnUnmounted, false)) {
      begin(true);
      return true;
    }
    sawUnmounted = true;
    return false;
  }

  Reaction probed(const ProbeResult& result) override {
    folderProbe.markChecked(std::chrono::steady_clock::now());
    remountOnUnmounted = false;
    const bool wasUnmounted = std::exchange(sawUnmounted, false);
    const bool deviceChanged =
        automount && result.observedDevice && folderIdentity && *result.observedDevice != folderIdentity->device;
    // A successful stat cannot vouch for a failed directory read. Only a completed listing clears its backoff.
    if (wasUnmounted || deviceChanged || silentScanErrors != 0) {
      folderProbe.setStampDistrusted(false);
      begin(true, silentScanErrors != 0);
      return {.changed = true, .stampChanged = result.stamp && result.stamp->usable()};
    }
    const auto match = folderProbe.compareStamp(result.stamp);
    if (match == FolderProbe::StampMatch::Changed) {
      begin(true);
      return {.changed = true, .stampChanged = true};
    }
    if (snapshot.status != DirectoryStatus::Ready || (scan && scan->enumerating) || patch.running()) {
      return {};
    }
    const bool canCompareFingerprint = result.enumerated
        && result.enumerationComplete
        && (entryLimit == 0
            || snapshot.entries.size() < entryLimit
            || result.nameFingerprint.count < snapshot.entries.size());
    if (canCompareFingerprint && result.nameFingerprint != currentNamesFingerprint()) {
      const bool missed = match == FolderProbe::StampMatch::Same;
      if (missed) {
        folderProbe.setStampDistrusted(true);
      }
      begin(true);
      return {.changed = true, .stampMissedChange = missed};
    }
    std::vector<std::string> changedNames;
    bool structural = false;
    for (const auto& obs : result.observations) {
      const auto idx = identities.findIndex(obs.name);
      if (!idx || *idx >= snapshot.entries.size()) {
        continue;
      }
      const auto* known = snapshot.entries.known(*idx);
      if (known && childObservationChanged(*known, obs, structural)) {
        changedNames.push_back(obs.name);
      }
    }
    if (changedNames.empty()) {
      return {};
    }
    if (structural || changedNames.size() > kMaxIncrementalBatch) {
      begin(true);
    } else {
      beginPatch(std::move(changedNames), true);
    }
    return {.changed = true};
  }

  void flushDeferredUpdates() {
    if (updatesDeferred) {
      return;
    }
    const bool hadDirty = dirty;
    const bool hadRefresh = std::exchange(deferredRefresh, false);
    const bool hadInvalidateFacts = std::exchange(deferredInvalidateFacts, false);
    if (hadDirty) {
      if (!scan || !scan->enumerating) {
        begin(snapshot.status == DirectoryStatus::Ready, true, true);
      }
      return;
    }
    if (hadRefresh) {
      if (scan && scan->enumerating) {
        dirty = true;
      } else if (snapshot.status == DirectoryStatus::Ready) {
        begin(true, hadInvalidateFacts);
      } else if (snapshot.status == DirectoryStatus::Error) {
        begin(false);
      }
      return;
    }
    facts->resumeRefresh();
    syncProbe();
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
    if (scan) {
      scan->preparation.cancel();
    }
    patch.cancel();
    // Row indices still refer to the published catalogue until a different listing replaces it.
    facts->stop(preserveFacts);
    contentTypes->stop();
    decorator->stop();
    // Media requests and probes intentionally survive: a rescan keeps the location, and pending cells must not
    // wait on a pipeline a churn cycle wiped. stop() ends them.
    if (timer != 0) {
      g_source_remove(std::exchange(timer, 0));
    }
    if (scan) {
      g_cancellable_cancel(scan->cancellable.get());
      scan.reset();
    }
    dirty = false;
    monitorChangedChildren.clear();
    monitorHasContentChange = false;
  }

  void stop() {
    if (network) {
      network->setChangedCallback({});
      network.reset();
    }
    folderProbe.stop();
    stopScan();
    unannouncedIds.clear();
    haveListing = false;
    media->stop();
    monitor.stop();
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
      identities.rebase(snapshot.entries);
      entriesAccessInvalidated = true;
    }
  }

  void publishMetadata() {
    snapshot.metadata = scan->metadata;
    snapshot.metadataLoading = scan->accessPending || scan->filesystemPending;
    snapshot.accessError = scan->accessError;
    snapshot.filesystemError = scan->filesystemError;
  }

  void metadataCompleted() {
    if (!dirty && !scan->enumerating && snapshot.status == DirectoryStatus::Ready) {
      if (scan->silent) {
        if (scan->accessPending || scan->filesystemPending) {
          return;
        }
        if (snapshot.metadata == scan->metadata
            && snapshot.accessError == scan->accessError
            && snapshot.filesystemError == scan->filesystemError
            && !snapshot.metadataLoading) {
          return;
        }
      }
      publishMetadata();
      notify();
    }
  }

  void queryMetadata() {
    const auto file = gioFile(*snapshot.location);
    g_file_query_info_async(
        file.get(), kFolderMetadataAttributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, G_PRIORITY_DEFAULT,
        scan->cancellable.get(),
        [](GObject* source, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          GError* error = nullptr;
          const GioPtr<GFileInfo> info(g_file_query_info_finish(G_FILE(source), result, &error));
          if (const auto state = request->state.lock();
              state && state->scan == request->scan && request->scan->accessPending) {
            request->scan->accessPending = false;
            if (info) {
              request->scan->metadata.access = readFileAccess(info.get());
              // Native listings capture their baseline stamp via statx (same syscall as probes) so mixed-precision
              // FUSE drivers never produce a one-time GIO-vs-statx mismatch.
              if (!request->scan->local || !request->scan->stamp) {
                request->scan->stamp = readInfoStamp(info.get(), request->scan->local);
                if (!request->scan->enumerating) {
                  state->updateStamp(*request->scan->stamp);
                }
              }
            } else if (error != nullptr) {
              request->scan->accessError = fileError(*error);
            }
            // GVfs serializes administrator authorization, so the filesystem request waits for access facts.
            if (request->scan->folder->isAdmin()) {
              if (info) {
                state->queryFilesystem();
              } else {
                request->scan->filesystemPending = false;
                request->scan->filesystemError = request->scan->accessError;
              }
            }
            state->metadataCompleted();
          }
          g_clear_error(&error);
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    if (!scan->folder->isAdmin()) {
      queryFilesystem();
    }
  }

  void queryFilesystem() {
    const auto file = gioFile(*snapshot.location);
    g_file_query_filesystem_info_async(
        file.get(), kFilesystemAttributes, G_PRIORITY_DEFAULT, scan->cancellable.get(),
        [](GObject* source, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          GError* error = nullptr;
          const GioPtr<GFileInfo> info(g_file_query_filesystem_info_finish(G_FILE(source), result, &error));
          if (const auto state = request->state.lock();
              state && state->scan == request->scan && request->scan->filesystemPending) {
            request->scan->filesystemPending = false;
            if (info) {
              request->scan->metadata.filesystem = readFilesystemInfo(info.get());
            } else if (error != nullptr) {
              request->scan->filesystemError = fileError(*error);
            }
            state->metadataCompleted();
          }
          g_clear_error(&error);
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
  }

  void schedule() {
    if (updatesDeferred) {
      dirty = true;
      return;
    }
    if (timer != 0) {
      return;
    }
    // A folder that changes continuously is rescanned at most every other scan duration, so scanning cannot
    // consume the whole main thread. For active writes in large directories, coalesce into a single leading-edge
    // window before patching modified children in place, without restarting the timer on further writes.
    auto delay = std::clamp(2 * lastScanDuration, kMonitorDelay, kMaxMonitorDelay);
    if (monitorHasContentChange) {
      delay = std::max(delay, kMonitorWriteDelay);
    }
    timer = g_timeout_add_full(
        G_PRIORITY_DEFAULT, static_cast<guint>(delay.count()),
        [](gpointer data) -> gboolean {
          if (const auto state = static_cast<std::weak_ptr<State>*>(data)->lock()) {
            state->timer = 0;
            if (state->updatesDeferred) {
              state->dirty = true;
            } else if (!state->dirty && !state->monitorChangedChildren.empty()) {
              state->patchChangedChildren();
            } else {
              state->begin(state->snapshot.status == DirectoryStatus::Ready, true, true);
            }
          }
          return G_SOURCE_REMOVE;
        },
        new std::weak_ptr<State>(weak_from_this()),
        [](gpointer data) { delete static_cast<std::weak_ptr<State>*>(data); }
    );
  }

  void patchChangedChildren() {
    if (patch.running()) {
      return; // applyInPlacePatch() schedules the waiting names.
    }
    // Writes also change the free space, which a rescan would have refreshed.
    if (!scan->filesystemPending) {
      scan->filesystemPending = true;
      scan->filesystemError.reset();
      queryFilesystem();
    }
    std::vector<std::string> names(monitorChangedChildren.begin(), monitorChangedChildren.end());
    monitorChangedChildren.clear();
    monitorHasContentChange = false;
    beginPatch(std::move(names), true);
  }

  void monitorChanged(GFile* file, GFile* other, GFileMonitorEvent event) override {
    const auto self = shared_from_this();
    // Identities are keyed by child name; events about the folder itself or other locations name no child.
    const auto folder = gioFile(*snapshot.location);
    const auto childName = [&](GFile* child) {
      return GString(g_file_has_parent(child, folder.get()) != FALSE ? g_file_get_basename(child) : nullptr);
    };
    const auto name = childName(file);
    // For large directories, non-structural single-child content changes (e.g. active recordings) patch
    // only the changed child(ren) in place after a bounded coalesce window instead of rescanning the
    // entire directory on every write chunk.
    const bool isNonStructuralChildEvent = name != nullptr
        && std::string_view(name.get()) != ".hidden"
        && (event == G_FILE_MONITOR_EVENT_CHANGED || event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT);
    if (isNonStructuralChildEvent
        && snapshot.status == DirectoryStatus::Ready
        && snapshot.entries.size() > kLargeDirPatchThreshold
        && !dirty
        && !updatesDeferred
        // A running scan may have read the child already, and a discarded one still owes its full rescan.
        && scan
        && !scan->enumerating) {
      const auto idx = identities.findIndex(name.get());
      if (idx && *idx < snapshot.entries.size()) {
        const auto brief = snapshot.entries.brief(*idx);
        const bool canPatch = !brief.symlink
            && !snapshot.location->isRecent()
            && !snapshot.location->isAdmin()
            && !snapshot.location->isNetworkDiscovery()
            && (monitorChangedChildren.size() < kMaxIncrementalBatch || monitorChangedChildren.contains(name.get()));
        if (canPatch) {
          monitorChangedChildren.emplace(name.get());
          if (event == G_FILE_MONITOR_EVENT_CHANGED) {
            monitorHasContentChange = true;
          }
          schedule();
          return;
        }
      }
    }
    if (!monitorChangedChildren.empty()) {
      // The rescan covers the waiting writes and must not sit out their longer delay.
      monitorChangedChildren.clear();
      monitorHasContentChange = false;
      if (timer != 0) {
        g_source_remove(std::exchange(timer, 0));
      }
    }
    // Same-directory renames transfer the source identity. A first addition can
    // acknowledge an entry a refresh already discovered; replacements and
    // delete/create sequences still get a new identity at the same name.
    if (event == G_FILE_MONITOR_EVENT_RENAMED && other != nullptr) {
      const auto id = name ? identities.find(name.get()) : std::nullopt;
      if (name) {
        if (id) {
          unannouncedIds.erase(*id);
        }
        identities.set(name.get(), std::nullopt);
      }
      if (const auto otherName = childName(other)) {
        if (const auto previous = identities.find(otherName.get())) {
          unannouncedIds.erase(*previous);
        }
        identities.set(otherName.get(), id);
      }
    } else if (
        name
        && (event == G_FILE_MONITOR_EVENT_DELETED
            || event == G_FILE_MONITOR_EVENT_MOVED_OUT
            || event == G_FILE_MONITOR_EVENT_CREATED
            || event == G_FILE_MONITOR_EVENT_MOVED_IN)
    ) {
      const auto id = identities.find(name.get());
      const bool firstAddition = id
          && unannouncedIds.erase(*id) != 0
          && (event == G_FILE_MONITOR_EVENT_CREATED || event == G_FILE_MONITOR_EVENT_MOVED_IN);
      if (!firstAddition) {
        identities.set(name.get(), std::nullopt);
      }
    }
    dirty = true;
    if (updatesDeferred) {
      deferredRefresh = true;
      return;
    }
    if (!scan || !scan->enumerating) {
      schedule();
      if (!snapshot.metadataLoading && event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED) {
        // A child's permissions can change without affecting the mount's lock badges.
        const auto readOnly = snapshot.metadata.filesystem.readOnly;
        invalidateMetadata(true);
        if (name) {
          snapshot.metadata.filesystem.readOnly = readOnly;
        }
        notify();
      }
    }
  }

  void monitorStarted(std::optional<FileError> error) override {
    const auto self = shared_from_this();
    if (error) {
      snapshot.monitorError = std::move(error);
      syncProbe();
    } else {
      // Cover changes between the initial enumeration and monitor attachment.
      dirty = true;
      if (!scan || !scan->enumerating) {
        schedule();
      }
    }
    notify();
  }

  void watch() {
    if (auto error = monitor.start(*snapshot.location)) {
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
    for (auto& entry : entries) {
      entry.id = resolveId ? resolveId(entry) : identities.find(entry.name).value_or(0);
      if (!entry.id) {
        entry.id = nextId++;
      }
    }
    snapshot.entries = std::move(entries);
    identities.index(snapshot.entries);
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
    folderProbe.stop();
    stopScan(silent);
    scanStarted = std::chrono::steady_clock::now();
    const bool matchByIdentity = !monitored();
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
    scan->matchByIdentity = matchByIdentity;
    scan->parent = gioFile(*snapshot.location);
    scan->folder = std::make_shared<const Location>(*snapshot.location);
    scan->local =
        g_file_is_native(scan->parent.get()) != FALSE && g_file_has_uri_scheme(scan->parent.get(), "file") != FALSE;
    const GString localPath(scan->local ? g_file_get_path(scan->parent.get()) : nullptr);
    scan->local = scan->local && localPath;
    scan->path = localPath ? localPath.get() : "";
    icons.setLocalFolder(localPath.get());
    contentTypes->begin(scan->path);
    decorator->begin(scan->path);
    if (scan->local) {
      runJob<OpenedSystemMount>(
          scan->preparation,
          [location = *snapshot.location, token = scan->preparation] {
            return openSystemMountWithConfig(location, token);
          },
          [weak = weak_from_this(), pending = scan](JobResult<OpenedSystemMount> result) {
            const auto state = weak.lock();
            if (!state || state->scan != pending || pending->preparation.cancelled()) {
              return;
            }
            if (!result) {
              state->complete(result.error());
              return;
            }
            pending->mount = std::move(result->root);
            state->automountConfig = std::move(result->configuration);
            state->automount = pending->mount.valid() || state->folderProbe.policy().forceAutomount;
            if (state->automount) {
              state->networkFs = true;
              pending->matchByIdentity = true;
              state->monitor.stop();
              state->snapshot.monitorError =
                  FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.network-refresh")};
            } else if (!state->monitor.active() && !state->folderProbe.policy().skipLocalMonitor) {
              state->watch();
            }
            state->queryMetadata();
            state->listNatively();
          }
      );
    } else {
      if (!monitor.active()) {
        watch();
      }
      // Each administrator request can authorize separately, so listing must succeed before metadata starts.
      if (!scan->folder->isAdmin()) {
        queryMetadata();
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
    struct Job {
      std::string path;
      std::size_t limit = 0;
      NativeListing listing;
      bool catalogue = false;
    };
    auto* task = g_task_new(
        nullptr, scan->cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          auto& job = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock(); state && state->scan == request->scan) {
            state->listed(std::move(job.listing));
          }
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    g_task_set_task_data(
        task,
        new Job{.path = scan->path, .limit = entryLimit, .listing = {}, .catalogue = catalogueEnabled && !resolveId},
        [](gpointer data) { delete static_cast<Job*>(data); }
    );
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& job = *static_cast<Job*>(data);
      job.listing = listNativeFolder(job.path, job.limit, cancellable, job.catalogue);
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  void listed(NativeListing listing) {
    scan->network =
        listing.network || (folderProbe.policy().networkCheck && folderProbe.policy().networkCheck(scan->path));
    networkFs = scan->network || automount;
    if (networkFs) {
      scan->matchByIdentity = true;
    }
    if (scan->background && folderProbe.policy().backgroundScanErrorOverride) {
      if (auto forced = folderProbe.policy().backgroundScanErrorOverride()) {
        complete(std::move(forced));
        return;
      }
    }
    if (listing.folderStamp) {
      scan->stamp = listing.folderStamp;
    }
    if (listing.folderIdentity) {
      folderIdentity = listing.folderIdentity;
      if (folderProbe.policy().probeDeviceOverride) {
        if (const auto overridden = folderProbe.policy().probeDeviceOverride()) {
          folderIdentity->device = *overridden;
        }
      }
    }
    if (listing.unsupported) {
      enumerate();
      return;
    }
    if (listing.catalogue) {
      auto& catalogue = *listing.catalogue;
      for (std::size_t i = 0; i < catalogue.items.size(); ++i) {
        const auto brief = catalogue.brief(i);
        const auto previous = scan->matchByIdentity
            ? identities.findMatchingCatalogue(brief.name, catalogue.items[i].inodeHint, brief.type, brief.symlink)
            : identities.find(brief.name);
        catalogue.items[i].id = previous ? *previous : nextId++;
      }
      scan->catalogue = std::move(listing.catalogue);
    }
    // A folder lists each name once, so IDs come straight from the published table without a scan table.
    for (auto& entry : listing.entries) {
      if (resolveId) {
        entry.id = resolveId(entry);
      } else if (
          const auto previous = scan->matchByIdentity ? identities.findMatching(entry) : identities.find(entry.name)
      ) {
        entry.id = *previous;
      } else {
        entry.id = nextId++;
      }
    }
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

  // A name keeps its previous ID within this session; new names get new ones.
  std::uint64_t identify(const DirectoryEntry& entry) {
    if (resolveId) {
      return resolveId(entry);
    }
    const auto [identity, inserted] = scan->identities.try_emplace(entry.name, 0);
    if (inserted) {
      identity->second =
          (scan->matchByIdentity ? identities.findMatching(entry) : identities.find(identity->first)).value_or(0);
      if (identity->second == 0) {
        identity->second = nextId++;
      }
    }
    return identity->second;
  }

  void enumerate() {
    const auto attributes = listingAttributes(*scan->folder, scan->local, scan->network);
    g_file_enumerate_children_async(
        scan->parent.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, G_PRIORITY_DEFAULT,
        scan->cancellable.get(),
        [](GObject* source, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          GError* error = nullptr;
          request->scan->enumerator.reset(g_file_enumerate_children_finish(G_FILE(source), result, &error));
          if (const auto state = request->state.lock(); state && state->scan == request->scan) {
            if (error != nullptr) {
              state->enumerationFailed(fileError(*error));
            } else {
              state->nextBatch();
            }
          }
          g_clear_error(&error);
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
  }

  void enumerationFailed(FileError error) {
    if (error.kind != FileErrorKind::Unsupported || scan->local || scan->folder->isTrash()) {
      complete(std::move(error));
      return;
    }
    runJob<FileError>(
        [location = *snapshot.location, error = std::move(error)] { return directoryOpenError(location, error); },
        [weak = weak_from_this(), requested = scan](JobResult<FileError> result) {
          if (const auto state = weak.lock(); state && state->scan == requested) {
            state->complete(result ? std::move(*result) : std::move(result.error()));
          }
        }
    );
  }

  void append(GFileInfo* info) {
    auto entry = readEntry(info, scan->folder, icons, scan->local);
    entry.id = identify(entry);
    media->retain(entry);
    scan->entries.push_back(std::move(entry));
  }

  void nextBatch() {
    g_file_enumerator_next_files_async(
        scan->enumerator.get(), kBatchSize, G_PRIORITY_DEFAULT, scan->cancellable.get(),
        [](GObject* source, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          GError* error = nullptr;
          GList* infos = g_file_enumerator_next_files_finish(G_FILE_ENUMERATOR(source), result, &error);
          if (const auto state = request->state.lock(); state && state->scan == request->scan) {
            if (error != nullptr) {
              state->complete(fileError(*error));
            } else if (infos == nullptr) {
              state->complete(std::nullopt);
            } else {
              // Request the next batch before converting this one, so GIO's worker overlaps this thread's work.
              // A batch that can reach the entry limit decides first whether another request is needed.
              const bool prefetch =
                  state->entryLimit == 0 || state->scan->entries.size() + g_list_length(infos) < state->entryLimit;
              if (prefetch) {
                state->nextBatch();
              }
              bool limited = false;
              for (const GList* item = infos; item != nullptr; item = item->next) {
                if (state->entryLimit && state->scan->entries.size() >= state->entryLimit) {
                  limited = true;
                  break;
                }
                state->append(G_FILE_INFO(item->data));
              }
              if (limited) {
                state->complete(FileError{FileErrorKind::Unsupported, i18n::tr("location.listing.tree-limit")});
              } else {
                state->publishIncrementalBatch();
                if (!prefetch && state->scan == request->scan) {
                  state->nextBatch();
                }
              }
            }
          }
          g_list_free_full(infos, g_object_unref);
          g_clear_error(&error);
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
  }

  // Prefers the identities monitor events maintained during this scan, keeps the scan's IDs unique, and keeps the
  // live identities of names the scan missed for the follow-up rescan.
  void reconcileChurnedIdentities() {
    std::unordered_set<std::uint64_t> used;
    if (scan->catalogue) {
      auto& catalogue = *scan->catalogue;
      used.reserve(catalogue.items.size());
      for (std::size_t i = 0; i < catalogue.items.size(); ++i) {
        auto& item = catalogue.items[i];
        const auto name = catalogue.brief(i).name;
        if (const auto live = identities.find(name)) {
          item.id = *live;
        }
        if (!used.insert(item.id).second) {
          item.id = nextId++;
          used.insert(item.id);
        }
        scan->identities.insert_or_assign(std::string(name), item.id);
      }
    } else {
      used.reserve(scan->entries.size());
      for (auto& entry : scan->entries) {
        if (const auto live = identities.find(entry.name)) {
          entry.id = *live;
        }
        if (!used.insert(entry.id).second) {
          entry.id = nextId++;
          used.insert(entry.id);
        }
        scan->identities.insert_or_assign(entry.name, entry.id);
      }
    }
    identities.forEach([&](std::string_view name, std::uint64_t id) {
      if (!used.contains(id)) {
        scan->identities.try_emplace(std::string(name), id);
      }
    });
  }

  // Updates existing non-symlink rows in place (or refreshes cached catalogue facts) without touching the probe stamp;
  // any structural change (create, delete, replacement, type/symlink change, or custom folder icon) falls back to
  // a silent full rescan.
  void beginPatch(std::vector<std::string> names, bool invalidateMetadata) {
    if (!scan
        || !snapshot.location
        || snapshot.status != DirectoryStatus::Ready
        || scan->enumerating
        || patch.running()
        || names.empty()) {
      return;
    }
    if (snapshot.entries.isCatalogue()) {
      if (invalidateMetadata) {
        std::vector<std::size_t> matched;
        bool allPresent = true;
        for (const auto& name : names) {
          if (const auto idx = identities.findIndex(name); idx && *idx < snapshot.entries.size()) {
            if (!scan->network && snapshot.entries.brief(*idx).type == FileType::Directory) {
              allPresent = false;
              break;
            }
            if (snapshot.entries.known(*idx) != nullptr) {
              matched.push_back(*idx);
            }
          } else {
            allPresent = false;
            break;
          }
        }
        if (allPresent) {
          facts->refresh(matched);
          return;
        }
      }
      begin(true, invalidateMetadata);
      return;
    }

    for (const auto& name : names) {
      const auto idx = identities.findIndex(name);
      if (!idx || *idx >= snapshot.entries.size()) {
        begin(true, invalidateMetadata);
        return;
      }
      const auto& existing = snapshot.entries[*idx];
      if (existing.symlink || (invalidateMetadata && !scan->network && existing.type == FileType::Directory)) {
        begin(true, invalidateMetadata);
        return;
      }
    }

    folderProbe.stop();
    patch.start(
        {.folder = scan->folder,
         .localPath = scan->path,
         .names = std::move(names),
         .network = scan->network || networkFs,
         .automountConfig = automount ? automountConfig : std::nullopt,
         .automountMountedCheck = automount ? folderProbe.policy().automountMountedCheck : nullptr},
        [weak = weak_from_this(), invalidateMetadata](FolderPatch::Result result) {
          if (const auto state = weak.lock()) {
            state->patchRead(std::move(result), invalidateMetadata);
          }
        }
    );
  }

  void patchRead(FolderPatch::Result result, bool invalidateMetadata) {
    if (!result && result.error() == FolderPatch::Failure::Unmounted) {
      sawUnmounted = true;
      syncProbe();
    } else if (updatesDeferred && snapshot.status == DirectoryStatus::Ready) {
      deferredRefresh = true;
      deferredInvalidateFacts = deferredInvalidateFacts || invalidateMetadata;
    } else if (result) {
      applyInPlacePatch(std::move(*result), invalidateMetadata);
    } else {
      begin(true, invalidateMetadata);
    }
  }

  void applyInPlacePatch(std::vector<DirectoryEntry> patched, bool invalidateMetadata) {
    if (snapshot.entries.isCatalogue()) {
      begin(true, invalidateMetadata);
      return;
    }
    std::vector<DirectoryEntry> nextEntries(snapshot.entries.begin(), snapshot.entries.end());
    const bool matchByIdentity = !monitored();
    bool onChange = false;

    for (auto& entry : patched) {
      const auto idx = identities.findIndex(entry.name);
      if (!idx || *idx >= nextEntries.size()) {
        begin(true, invalidateMetadata);
        return;
      }
      const auto& prev = nextEntries[*idx];
      if (entry.symlink
          || prev.symlink
          || entry.type != prev.type
          || entry.hidden != prev.hidden
          || entry.displayName() != prev.displayName()) {
        begin(true, invalidateMetadata);
        return;
      }
      if (resolveId) {
        entry.id = resolveId(entry);
      } else if (matchByIdentity) {
        const auto matched = identities.findMatching(entry);
        if (!matched || *matched != prev.id) {
          begin(true, invalidateMetadata);
          return;
        }
        entry.id = prev.id;
      } else {
        entry.id = prev.id;
      }
      completeRow(entry);
      if (!sameEntry(prev, entry) || prev.id != entry.id || !sameIcon(prev.icon, entry.icon)) {
        nextEntries[*idx] = std::move(entry);
        onChange = true;
      }
    }

    if (!onChange) {
      if (dirty || !monitorChangedChildren.empty()) {
        schedule();
      } else {
        syncProbe();
      }
      return;
    }

    const auto now = std::chrono::steady_clock::now();
    ++snapshot.generation;
    lastPublished = now;
    folderProbe.markChecked(now);
    entriesAccessInvalidated = false;
    snapshot.entries = DirectoryEntries(std::move(nextEntries));
    identities.index(snapshot.entries);
    const auto currentScan = scan;
    notify();
    if (scan != currentScan) {
      return;
    }
    if (dirty || !monitorChangedChildren.empty()) {
      schedule();
    } else {
      syncProbe();
    }
  }

  bool complete(std::optional<FileError> error) {
    const auto now = std::chrono::steady_clock::now();
    lastScanDuration = std::chrono::duration_cast<std::chrono::milliseconds>(now - scanStarted);
    folderProbe.markChecked(now);
    scan->enumerating = false;
    closeEnumerator(scan->enumerator.get());
    scan->enumerator.reset();
    scan->mount = {};
    if (updatesDeferred && scan->background && !error) {
      scan->accessPending = false;
      scan->filesystemPending = false;
      deferredRefresh = true;
      deferredInvalidateFacts = deferredInvalidateFacts || scan->invalidateCatalogueFacts;
      if (!scan->silent) {
        dirty = true;
      }
      return false;
    }
    const bool churned = dirty;
    if (churned && now - lastPublished < kChurnPublishInterval) {
      stopScan(scan->silent);
      schedule();
      return false;
    }
    // Without active polling, retry once before surfacing the error (testUnpolledReadRecovery). Deferred updates
    // retry when they resume (testAutomountPatchAndRetry).
    const bool retryOnProbe = canProbe();
    if (scan->silent
        && error
        && snapshot.status == DirectoryStatus::Ready
        && (needsProbe() || monitored())
        && (retryOnProbe || updatesDeferred || silentScanErrors == 0)
        && (error->kind == FileErrorKind::Unavailable
            || error->kind == FileErrorKind::NotMounted
            || error->kind == FileErrorKind::Other)) {
      // Keep the last good listing and its metadata together, even if a late GIO reply arrives.
      scan->accessPending = false;
      scan->filesystemPending = false;
      recordProbeError(silentScanErrors);
      if (churned || !retryOnProbe) {
        schedule();
      } else {
        syncProbe();
      }
      return false;
    }
    // A folder that keeps changing still publishes its latest complete scan at that interval, then rescans.
    if (churned && !resolveId) {
      reconcileChurnedIdentities();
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
      sawUnmounted = false;
      silentScanErrors = 0;
    }
    if (scan->silent
        && !error
        && !churned
        && snapshot.status == DirectoryStatus::Ready
        && sameListing(snapshot.entries, nextEntries)) {
      // The listing settles every earlier event, so names that came and went need no record.
      identities.index(snapshot.entries);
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
      if (scan == currentScan) {
        metadataCompleted();
      }
      if (scan == currentScan) {
        if (scan->stamp) {
          updateStamp(*scan->stamp);
        } else {
          syncProbe();
        }
      }
      return true;
    }
    if (scan->silent) {
      ++snapshot.generation;
    }
    lastPublished = now;
    const auto replaced = snapshot.entries.size();
    snapshot.entries = std::move(nextEntries);
    namesFingerprint.reset();
    const bool acknowledgeAdditions = haveListing && monitor.active() && !error;
    if (!unannouncedIds.empty() || acknowledgeAdditions) {
      auto pending = std::move(unannouncedIds);
      unannouncedIds.clear();
      for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
        const auto entry = snapshot.entries.brief(i);
        if (pending.contains(entry.id)
            || (acknowledgeAdditions && !identities.find(entry.name) && !identities.changed(entry.name))) {
          unannouncedIds.insert(entry.id);
        }
      }
    }
    haveListing = !error;
    facts->clear();
    media->prune();
    snapshot.contentTypesPending = contentTypes->published() && !error;
    const bool trim = std::max(replaced, snapshot.entries.size()) >= kHeapTrimEntries;
    entriesAccessInvalidated = false;
    identities.index(snapshot.entries);
    if (!resolveId) {
      // The published entries carry the scan's names and IDs; only other names stay in the change table.
      for (const auto& [name, id] : scan->identities) {
        if (identities.find(name) != id) {
          identities.set(name, id);
        }
      }
      scan->identities = {};
    }
    snapshot.error = std::move(error);
    if (snapshot.location->isTrash() && snapshot.error && snapshot.error->kind == FileErrorKind::Unsupported) {
      snapshot.error->message = i18n::tr("location.listing.trash-unavailable");
    }
    snapshot.incrementalResults = false;
    snapshot.status = snapshot.error ? DirectoryStatus::Error : DirectoryStatus::Ready;
    if (snapshot.error) {
      g_cancellable_cancel(scan->cancellable.get());
      invalidateMetadata(false);
    } else {
      if (!scan->silent || (!scan->accessPending && !scan->filesystemPending)) {
        publishMetadata();
      }
      if (scan->folder->isAdmin()) {
        queryMetadata();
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
        schedule();
      } else if (!snapshot.error) {
        if (scan->stamp) {
          updateStamp(*scan->stamp);
        } else {
          syncProbe();
        }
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
              linksToDirectory ? std::move(linksToDirectory) : LinkTargetCheck(luciole::linksToDirectory),
              std::move(mediaFacts)
          )
      ) {
  m_state->entryLimit = entryLimit;
  m_state->resolveId = std::move(resolveId);
}

luciole::DirectorySession::~DirectorySession() {
  m_state->changed = {};
  m_state->stop();
}

void luciole::DirectorySession::open(const Location& location) {
  const auto state = m_state;
  state->stop();
  state->identities.clear();
  state->decorator->forget();
  state->networkFs = false;
  state->automount = false;
  state->sawUnmounted = false;
  state->remountOnUnmounted = false;
  state->silentScanErrors = 0;
  state->automountConfig.reset();
  state->folderIdentity.reset();
  state->visibleEntries.clear();
  state->deferredRefresh = false;
  state->deferredInvalidateFacts = false;
  state->folderProbe.reset();
  state->namesFingerprint.reset();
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
    if (!state->monitor.active()) {
      state->snapshot.monitorError.reset();
    }
    state->deferredRefresh = false;
    state->deferredInvalidateFacts = false;
    state->silentScanErrors = 0;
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
  if (state->updatesDeferred) {
    state->deferredRefresh = true;
    state->deferredInvalidateFacts = state->deferredInvalidateFacts || invalidateCatalogueFacts;
    return;
  }
  if (state->scan && state->scan->enumerating) {
    state->dirty = true;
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
  if (state->network || !state->snapshot.location || state->snapshot.status != DirectoryStatus::Ready) {
    return;
  }
  if (!state->scan || state->scan->enumerating || !state->decorator->hasLinks()) {
    return;
  }
  if (state->updatesDeferred) {
    state->deferredRefresh = true;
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
  if (state->updatesDeferred) {
    state->deferredRefresh = true;
    state->deferredInvalidateFacts = state->deferredInvalidateFacts || invalidateMetadata;
    return;
  }
  if (unique.size() > kMaxIncrementalBatch
      || state->snapshot.status != DirectoryStatus::Ready
      || state->dirty
      || (state->scan && state->scan->enumerating)
      || state->patch.running()
      || (state->entryLimit > 0 && state->snapshot.entries.size() >= state->entryLimit)
      || state->snapshot.location->isRecent()
      || state->snapshot.location->isAdmin()
      || state->snapshot.location->isNetworkDiscovery()) {
    revalidate(invalidateMetadata);
    return;
  }
  state->beginPatch(std::move(unique), invalidateMetadata);
}

bool luciole::DirectorySession::monitored() const { return m_state->monitored(); }

bool luciole::DirectorySession::automount() const { return m_state->automount; }

std::optional<luciole::FolderIdentity> luciole::DirectorySession::folderIdentity() const {
  return m_state->folderIdentity;
}

void luciole::DirectorySession::setPollingActive(bool active) {
  const auto state = m_state;
  if (state->pollingActive == active) {
    return;
  }
  state->pollingActive = active;
  if (!active) {
    state->remountOnUnmounted = false;
    state->folderProbe.stop();
    return;
  }
  state->remountOnUnmounted = state->automount;
  if (!state->canProbe()) {
    return;
  }
  state->syncProbe(state->folderProbe.focusCheckDue(std::chrono::steady_clock::now()));
}

void luciole::DirectorySession::setUpdatesDeferred(bool deferred) {
  const auto state = m_state;
  if (state->updatesDeferred == deferred) {
    return;
  }
  state->updatesDeferred = deferred;
  if (deferred) {
    state->folderProbe.stop();
    if (state->timer != 0) {
      g_source_remove(std::exchange(state->timer, 0));
      state->dirty = true;
    }
    return;
  }
  state->flushDeferredUpdates();
}

void luciole::DirectorySession::setVisibleEntries(std::vector<std::uint64_t> ids) {
  if (ids.size() > kMaxVisibleProbeEntries) {
    ids.resize(kMaxVisibleProbeEntries);
  }
  m_state->visibleEntries = std::move(ids);
  if (m_state->canProbe()) {
    m_state->syncProbe();
  }
}

void luciole::DirectorySession::setProbePolicy(ProbePolicy policy) {
  const auto state = m_state;
  state->folderProbe.setPolicy(std::move(policy));
  if (state->canProbe()) {
    state->syncProbe();
  }
}

void luciole::DirectorySession::cancel() {
  const auto state = m_state;
  state->stop();
  state->identities.clear();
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
