#include "fs/directory_session.h"

#include "fs/background_job.h"
#include "fs/blocking_workers.h"
#include "fs/custom_icons.h"
#include "fs/filename.h"
#include "fs/gio_interop.h"
#include "fs/heap_trim.h"
#include "fs/name_hash.h"
#include "fs/native_listing.h"
#include "fs/network_listing.h"
#include "fs/probe/folder_probe.h"
#include "fs/system_mounts.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <iterator>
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
  constexpr const char* kAttributes = G_FILE_ATTRIBUTE_STANDARD_NAME
      "," G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE
      "," G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK
      "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_ACCESS
      "," G_FILE_ATTRIBUTE_TIME_CREATED "," G_FILE_ATTRIBUTE_OWNER_USER "," G_FILE_ATTRIBUTE_OWNER_GROUP
      "," G_FILE_ATTRIBUTE_UNIX_MODE "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE
      "," G_FILE_ATTRIBUTE_ID_FILE "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
  // Mounted network shares omit per-child access(R/W/X) and content sniffing: on NFS/SMB those send synchronous
  // ACCESS and OPEN/READ RPCs per entry instead of letting READDIRPLUS satisfy enumeration.
  constexpr const char* kProbeAttributes =
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_READ "," G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE "," G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE
      "," G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE;
  std::string browseAttributes(std::uint8_t details, bool network) {
    std::string attributes = G_FILE_ATTRIBUTE_STANDARD_NAME
        "," G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE
        "," G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK
        "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_CHANGED
        ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
        "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
        "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE
        "," G_FILE_ATTRIBUTE_ID_FILE "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
    if (network) {
      // Without access::can-execute, the context menu's Run entry falls back to the mode's execute bits.
      details |= luciole::EntryDetails::Permissions;
    } else {
      attributes.append(kProbeAttributes);
    }
    for (const auto& [flag, attribute] :
         {std::pair{luciole::EntryDetails::Accessed, G_FILE_ATTRIBUTE_TIME_ACCESS},
          std::pair{luciole::EntryDetails::Created, G_FILE_ATTRIBUTE_TIME_CREATED},
          std::pair{luciole::EntryDetails::Owner, G_FILE_ATTRIBUTE_OWNER_USER},
          std::pair{luciole::EntryDetails::Group, G_FILE_ATTRIBUTE_OWNER_GROUP},
          std::pair{luciole::EntryDetails::Permissions, G_FILE_ATTRIBUTE_UNIX_MODE}}) {
      if ((details & flag) != 0) {
        attributes.append(",").append(attribute);
      }
    }
    return attributes;
  }
  // Local folders derive icons from the content type instead; see FileIconPool::getLocal.
  constexpr const char* kIconAttribute = G_FILE_ATTRIBUTE_STANDARD_ICON;
  constexpr const char* kTrashAttributes = G_FILE_ATTRIBUTE_TRASH_ORIG_PATH "," G_FILE_ATTRIBUTE_TRASH_DELETION_DATE;
  // When a Recent item was last used; GVfs's recent backend reports it.
  constexpr const char* kRecentModified = "recent::modified";
  constexpr int kBatchSize = 64;
  // Media probes run in small batches so a folder of videos never holds a worker for long.
  constexpr std::size_t kMediaBatch = 8;
  constexpr std::chrono::milliseconds kMediaPublishInterval{100};
  constexpr std::chrono::milliseconds kMaxMediaPublishInterval{1600};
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
  // The first sniffed content types publish after this long; each later batch waits twice as long as the previous
  // one, up to the maximum, so a large folder republishes only a few times.
  constexpr std::chrono::milliseconds kSniffPublishInterval{100};
  constexpr std::chrono::milliseconds kMaxSniffPublishInterval{1600};
  // The icon pass publishes and gives up its link worker after this long or this many entries, then queues again
  // behind the other passes; each later slice may run twice as long, up to the maximum.
  constexpr std::chrono::milliseconds kIconSliceInterval{100};
  constexpr std::chrono::milliseconds kMaxIconSliceInterval{1600};
  constexpr std::size_t kIconSliceEntries = 4096;
  // Bounds incremental single-entry patching and visible-child in-place edit probes.
  constexpr std::size_t kMaxIncrementalBatch = 32;
  constexpr std::size_t kMaxVisibleProbeEntries = 32;

  bool supportsProviderMonitor(const luciole::Location& location) {
    return location.isNetworkDiscovery() || location.isRecent() || location.isTrash();
  }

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

  // Session IDs by child name. Published entries already carry both, so the table indexes them (4 bytes a slot)
  // and only keeps the names monitor events changed since that publication.
  class NameIds {
  public:
    void clear() {
      m_entries = {};
      m_slots.clear();
      m_changes.clear();
    }

    // The first entry of a name wins, like the scan that assigned the IDs.
    void index(const luciole::DirectoryEntries& entries) {
      m_entries = entries;
      m_changes.clear();
      m_slots.assign(entries.empty() ? 0 : std::bit_ceil(entries.size() * 2), kEmpty);
      for (std::uint32_t i = 0; i < entries.size(); ++i) {
        const auto slot = probe(entries.brief(i).name);
        if (m_slots[slot] == kEmpty) {
          m_slots[slot] = i;
        }
      }
    }

    std::optional<std::size_t> findIndex(std::string_view name) const {
      if (m_slots.empty()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      return slot == kEmpty ? std::nullopt : std::optional<std::size_t>(slot);
    }

    std::optional<std::uint64_t> find(std::string_view name) const {
      if (const auto changed = m_changes.find(name); changed != m_changes.end()) {
        return changed->second;
      }
      if (m_slots.empty()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      return slot == kEmpty ? std::nullopt : std::optional(m_entries.brief(slot).id);
    }

    bool changed(std::string_view name) const { return m_changes.contains(name); }

    // For unmonitored refreshes: preserves an entry's ID when name, kind and (if reported) file identity match.
    std::optional<std::uint64_t> findMatching(const luciole::DirectoryEntry& entry) const {
      if (m_slots.empty() || m_changes.contains(entry.name)) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(entry.name)];
      if (slot == kEmpty) {
        return std::nullopt;
      }
      const auto* previous = m_entries.known(slot);
      if (!previous || previous->type != entry.type || previous->symlink != entry.symlink) {
        return std::nullopt;
      }
      const auto oldId = previous->identity();
      const auto newId = entry.identity();
      if (oldId && newId) {
        return *oldId == *newId ? std::optional(previous->id) : std::nullopt;
      }
      return !oldId && !newId ? std::optional(previous->id) : std::nullopt;
    }

    std::optional<std::uint64_t>
    findMatchingCatalogue(std::string_view name, std::uint64_t inodeHint, luciole::FileType type, bool symlink) const {
      if (m_slots.empty() || m_changes.contains(name) || !m_entries.isCatalogue()) {
        return std::nullopt;
      }
      const auto slot = m_slots[probe(name)];
      if (slot == kEmpty) {
        return std::nullopt;
      }
      const auto& previous = m_entries.catalogue()->items[slot];
      const bool sameInode = (previous.inodeHint == 0 && inodeHint == 0)
          || (previous.inodeHint != 0 && inodeHint != 0 && previous.inodeHint == inodeHint);
      return sameInode && previous.type == type && previous.symlink == symlink ? std::optional(previous.id)
                                                                               : std::nullopt;
    }

    // The indexed entries were replaced by copies in the same order with the same names and IDs.
    void rebase(const luciole::DirectoryEntries& entries) {
      if (!m_slots.empty()) {
        m_entries = entries;
      }
    }

    // nullopt forgets the name.
    void set(std::string_view name, std::optional<std::uint64_t> id) {
      if (const auto changed = m_changes.find(name); changed != m_changes.end()) {
        changed->second = id;
      } else {
        m_changes.emplace(std::string(name), id);
      }
    }

    // Every name with an ID.
    void forEach(const std::function<void(std::string_view, std::uint64_t)>& visit) const {
      for (const auto slot : m_slots) {
        if (slot != kEmpty && !m_changes.contains(std::string_view(m_entries.brief(slot).name))) {
          visit(m_entries.brief(slot).name, m_entries.brief(slot).id);
        }
      }
      for (const auto& [name, id] : m_changes) {
        if (id) {
          visit(name, *id);
        }
      }
    }

  private:
    static constexpr std::uint32_t kEmpty = UINT32_MAX;

    // The slot holding `name`, or the empty slot where it would go.
    std::size_t probe(std::string_view name) const {
      const auto mask = m_slots.size() - 1;
      for (auto slot = luciole::NameHash{}(name)&mask;; slot = (slot + 1) & mask) {
        if (m_slots[slot] == kEmpty || m_entries.brief(m_slots[slot]).name == name) {
          return slot;
        }
      }
    }

    luciole::DirectoryEntries m_entries;
    std::vector<std::uint32_t> m_slots;
    std::unordered_map<std::string, std::optional<std::uint64_t>, luciole::NameHash, std::equal_to<>> m_changes;
  };
} // namespace

namespace {
  // A Recent item stands for its target file. Its folder is shown as context, and the time it was last used, which
  // Recent sorts by, is its access time.
  void readRecentItem(GFileInfo* info, luciole::DirectoryEntry& entry) {
    if (const auto used = luciole::infoUint64(info, kRecentModified)) {
      entry.details.accessedSeconds = used;
    }
    const char* target = luciole::infoString(info, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
    if (target == nullptr) {
      return;
    }
    try {
      auto location = luciole::Location::fromUri(target);
      const auto parent = location.parent();
      const auto path = parent ? parent->nativePath() : std::nullopt;
      entry.setParentDisplayName(path ? luciole::filenameDisplayText(*path) : "");
      entry.setShortcutTarget(std::move(location));
    } catch (const std::invalid_argument&) {
      // A malformed target leaves the item without a file to open; it is never guessed from its name.
    }
  }
} // namespace

namespace luciole {
  luciole::DirectoryEntry readEntry(
      GFileInfo* info, const std::shared_ptr<const luciole::Location>& folder, luciole::FileIconPool& icons, bool local,
      bool trashFolder
  ) {
    const char* name = g_file_info_get_name(info);
    DirectoryEntry entry{
        .id = 0,
        .place = EntryPlace::inFolder(folder),
        .name = name,
        .type = fileType(g_file_info_get_file_type(info)),
        .hidden = infoBoolean(info, G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN).value_or(false) || name[0] == '.',
        .symlink = readIsSymlink(info) != FALSE,
        .size = std::nullopt,
        .modifiedSeconds = std::nullopt,
        .access = readFileAccess(info),
    };
    entry.setDisplayName(g_file_info_get_display_name(info));
    if (entry.type == FileType::Shortcut) {
      if (const char* target = infoString(info, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI)) {
        try {
          entry.setShortcutTarget(Location::fromUri(target));
        } catch (const std::invalid_argument&) {
          // A malformed provider target stays non-navigable; it is never guessed from display text.
        }
      }
    }
    entry.contentType = readContentType(info);
    entry.icon = local
        ? icons.getLocal(
              name, g_file_info_get_file_type(info), entry.contentType ? entry.contentType->c_str() : nullptr, *folder
          )
        : icons.get(info, *folder);
    if (trashFolder) {
      auto trash = readTrashInfo(info);
      entry.setParentDisplayName(trashOriginalParentText(trash));
      entry.setTrash(std::move(trash));
    }
    entry.details = readEntryMetadata(info);
    if (folder->isRecent()) {
      readRecentItem(info, entry);
    }
    entry.setIdentity(readFileIdentity(info));
    if (const auto size = infoUint64(info, G_FILE_ATTRIBUTE_STANDARD_SIZE); size && *size <= G_MAXINT64) {
      entry.size = size;
    }
    entry.contentRevision = readChangeRevision(info);
    entry.modifiedSeconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
    // Unlike g_file_info_get_etag, absent on children GIO could not stat is not a programming error here.
    if (const char* etag = infoString(info, G_FILE_ATTRIBUTE_ETAG_VALUE); etag != nullptr) {
      entry.setEtag(etag);
    }
    return entry;
  }
} // namespace luciole

struct luciole::DirectorySession::State final : FolderProbeHost, std::enable_shared_from_this<State> {
  std::size_t entryLimit = 0;
  bool catalogueEnabled = false;
  guint factsIdle = 0;
  std::unordered_map<std::size_t, std::uint8_t> factsRequested;
  std::unordered_set<std::size_t> factsForced;
  std::deque<std::size_t> factsOrder;
  FileIconPool icons;
  struct Scan {
    CancelToken preparation;
    Fd mount;
    GioPtr<GCancellable> cancellable{g_cancellable_new()};
    GioPtr<GFileEnumerator> enumerator;
    std::vector<DirectoryEntry> entries;
    std::optional<BrowseCatalogue> catalogue;
    bool factsRunning = false;
    std::unordered_map<std::size_t, std::uint8_t> factsInFlight;
    GioPtr<GFile> parent;
    // Shared by every entry of the scan; each entry's location is this folder's child.
    std::shared_ptr<const Location> folder;
    // Local path of a native listing, and the names whose contents its sniffing pass still has to read.
    std::string path;
    std::shared_ptr<const std::vector<std::string>> sniff = std::make_shared<const std::vector<std::string>>();
    std::size_t sniffed = 0;
    std::chrono::milliseconds sniffInterval = kSniffPublishInterval;
    // A native listing's symlinks by index, and the indices of those that lead to folders.
    std::shared_ptr<const std::vector<std::pair<std::size_t, std::string>>> links =
        std::make_shared<const std::vector<std::pair<std::size_t, std::string>>>();
    std::unordered_set<std::size_t> directoryLinks;
    // The newest link pass; older ones may still wait or run, and their results are dropped.
    std::uint64_t linkPass = 0;
    // A local listing's folders by name, for the icon pass. Links get their icons from the link pass, which already
    // follows them, so a link to a hung mount blocks one worker rather than both.
    std::shared_ptr<const std::vector<std::string>> iconCandidates = std::make_shared<const std::vector<std::string>>();
    // How many candidates the icon pass has read, the names among them with an icon, and those icons, shared between
    // entries with equal ones.
    std::size_t iconsChecked = 0;
    std::unordered_set<std::string, NameHash, std::equal_to<>> iconNames;
    std::vector<SharedFileIcon> iconShared;
    std::chrono::milliseconds iconInterval = kIconSliceInterval;
    // Identities of this scan's entries by name; the published entries replace State::identities, and this table
    // is dropped then.
    std::unordered_map<std::string, std::uint64_t> identities;
    bool local = false;
    bool network = false;
    bool trash = false;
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
  GioPtr<GFileMonitor> monitor;
  std::unique_ptr<NetworkListing> network;
  std::optional<CancelToken> monitorToken;
  bool monitorPending = false;
  NameIds identities;
  // A refresh can discover a new entry before its first addition notification arrives.
  std::unordered_set<std::uint64_t> unannouncedIds;
  bool haveListing = false;
  // Names in the published entries whose content type is still the name-based guess.
  std::unordered_set<std::string> unsniffed;
  std::uint64_t nextId = 1;
  IdResolver resolveId;
  LinkTargetCheck linksToDirectory;
  MediaFactsCheck mediaFacts;
  // Probed media facts by name; a rescan keeps them while the file's stamp is unchanged.
  struct MediaFact {
    FileType type = FileType::Unknown;
    InternedText contentType;
    std::optional<std::uint64_t> size;
    std::optional<std::uint64_t> modifiedSeconds;
    std::optional<ChangeRevision> contentRevision;
    std::shared_ptr<const EntryMedia> facts;

    static MediaFact stampOf(const DirectoryEntry& entry) {
      return {
          .type = entry.type,
          .contentType = entry.contentType,
          .size = entry.size,
          .modifiedSeconds = entry.modifiedSeconds,
          .contentRevision = entry.contentRevision,
          .facts = {}
      };
    }
    bool sameStamp(const MediaFact& other) const {
      return type == other.type
          && contentType == other.contentType
          && size == other.size
          && modifiedSeconds == other.modifiedSeconds
          && contentRevision == other.contentRevision;
    }
  };
  std::unordered_map<std::string, MediaFact, NameHash, std::equal_to<>> mediaByName;
  struct MediaRow {
    std::string name;
    MediaFact stamp;
    bool eligible = false;
  };
  struct MediaJob {
    std::string folder;
    std::vector<MediaRow> rows;
    MediaFactsCheck probe;
    CancelToken cancel;
  };
  std::unordered_map<std::size_t, std::uint64_t> mediaRequested;
  guint mediaIdle = 0;
  std::unordered_map<std::string, MediaFact, NameHash, std::equal_to<>> mediaPending;
  guint mediaPublishTimer = 0;
  std::chrono::milliseconds mediaPublishInterval{kMediaPublishInterval};
  bool mediaPublished = false;
  // The media pipeline outlives scan generations: rescans cancel the listing passes but keep pending requests and
  // in-flight probes, so churn cannot stall publication.
  bool mediaRunning = false;
  CancelToken mediaCancel;
  // Names of the published links that lead to folders. A rescan keeps them there until its own pass checks again.
  std::unordered_set<std::string, NameHash, std::equal_to<>> directoryLinkNames;
  // Icons that replace the listing's own: a link's target icon, a folder's custom icon. A rescan keeps them until its
  // own icon pass checks again.
  std::unordered_map<std::string, SharedFileIcon, NameHash, std::equal_to<>> iconOverrides;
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
  bool patchRunning = false;
  std::uint64_t patchSerial = 0;
  GioPtr<GCancellable> patchCancellable;
  std::optional<NameFingerprint> namesFingerprint;
  FolderProbe folderProbe;
  std::chrono::steady_clock::time_point scanStarted;
  std::chrono::steady_clock::time_point lastPublished;
  std::chrono::milliseconds lastScanDuration{0};

  ~State() { stop(); }

  bool monitored() const { return monitor != nullptr && !networkFs && !automount; }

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
    return !snapshot.entries.isCatalogue() || !visibleEntries.empty() || !factsOrder.empty();
  }

  bool canProbe() const override {
    return pollingActive
        && !updatesDeferred
        && !monitorPending
        && needsProbe()
        && snapshot.status == DirectoryStatus::Ready
        && (!scan || !scan->enumerating)
        && !patchRunning;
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
      for (const auto index : factsOrder) {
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
    if (snapshot.status != DirectoryStatus::Ready || (scan && scan->enumerating) || patchRunning) {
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

  void forceRefreshFacts(const std::vector<std::size_t>& indices) {
    if (!scan || scan->enumerating || snapshot.status != DirectoryStatus::Ready || !snapshot.entries.isCatalogue()) {
      return;
    }
    for (const auto index : indices) {
      if (index >= snapshot.entries.size()) {
        continue;
      }
      const auto* known = snapshot.entries.known(index);
      if (!known) {
        continue;
      }
      factsForced.insert(index);
      factsRequested[index] |= known->queriedDetails;
    }
    if (!updatesDeferred) {
      scheduleFacts();
    }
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
    if (!factsForced.empty()) {
      prepareFacts();
    }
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
        requestMedia(index, id);
      }
      details = static_cast<std::uint8_t>(details & ~EntryDetails::Media);
    }
    if (snapshot.status != DirectoryStatus::Ready
        || !snapshot.entries.isCatalogue()
        || index >= snapshot.entries.size()
        || snapshot.entries.brief(index).id != id
        || factsRequested.size() >= 1024) {
      return;
    }
    const auto* known = snapshot.entries.known(index);
    if (known && (known->metadataFailed || (known->queriedDetails & details) == details)) {
      return;
    }
    if (scan) {
      const auto inFlight = scan->factsInFlight.find(index);
      if (inFlight != scan->factsInFlight.end() && (inFlight->second & details) == details) {
        return;
      }
    }
    factsRequested[index] |= details;
    scheduleFacts();
  }

  void scheduleFacts() {
    if (factsRequested.empty() || factsIdle != 0 || !scan || dirty || scan->enumerating || scan->factsRunning) {
      return;
    }
    factsIdle = g_idle_add_full(
        G_PRIORITY_DEFAULT_IDLE,
        [](gpointer data) -> gboolean {
          if (const auto state = static_cast<std::weak_ptr<State>*>(data)->lock()) {
            state->factsIdle = 0;
            state->prepareFacts();
          }
          return G_SOURCE_REMOVE;
        },
        new std::weak_ptr<State>(weak_from_this()),
        [](gpointer data) { delete static_cast<std::weak_ptr<State>*>(data); }
    );
  }

  void prepareFacts() {
    if (!scan
        || dirty
        || scan->enumerating
        || scan->factsRunning
        || factsRequested.empty()
        || !snapshot.entries.isCatalogue()) {
      return;
    }
    struct Job {
      DirectoryEntries entries;
      std::shared_ptr<const Location> folder;
      bool network = false;
      std::vector<std::pair<std::size_t, std::uint8_t>> requests;
      std::unordered_map<std::size_t, std::uint8_t> forcedRequests;
      std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
      CatalogueValidation validation;
    };
    auto job = std::make_unique<Job>();
    job->entries = snapshot.entries;
    job->folder = scan->folder;
    job->network = scan->network;
    for (auto it = factsRequested.begin(); it != factsRequested.end() && job->requests.size() < 128;) {
      if (updatesDeferred && factsForced.contains(it->first)) {
        ++it;
        continue;
      }
      auto [index, details] = *it;
      it = factsRequested.erase(it);
      const bool forced = factsForced.erase(index) != 0;
      if (index >= snapshot.entries.size()) {
        continue;
      }
      if (const auto* known = snapshot.entries.known(index)) {
        if (!forced && (known->metadataFailed || (known->queriedDetails & details) == details)) {
          continue;
        }
        details |= known->queriedDetails;
      }
      if (forced) {
        job->forcedRequests[index] = details;
      }
      job->requests.emplace_back(index, details);
      scan->factsInFlight[index] = details;
    }
    if (job->requests.empty()) {
      return;
    }
    scan->factsRunning = true;
    auto* task = g_task_new(
        nullptr, scan->cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          auto& pendingJob = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock(); state && state->scan == request->scan) {
            request->scan->factsRunning = false;
            if (state->dirty) {
              state->requeueFacts();
              return;
            }
            request->scan->factsInFlight.clear();
            if (state->snapshot.entries.sameCatalogue(pendingJob.entries)) {
              if (pendingJob.validation.parentChanged || !pendingJob.validation.changed.empty()) {
                if (state->updatesDeferred) {
                  if (pendingJob.validation.parentChanged) {
                    state->dirty = true;
                  } else {
                    state->deferredRefresh = true;
                  }
                  if (!pendingJob.forcedRequests.empty()) {
                    state->deferredInvalidateFacts = true;
                  }
                  return;
                }
                if (pendingJob.validation.parentChanged) {
                  state->identities.clear();
                } else {
                  for (const auto index : pendingJob.validation.changed) {
                    state->identities.set(pendingJob.entries.brief(index).name, std::nullopt);
                  }
                }
                state->begin();
                return;
              }
              if (state->updatesDeferred && !pendingJob.forcedRequests.empty()) {
                for (const auto& [index, details] : pendingJob.forcedRequests) {
                  state->factsForced.insert(index);
                  state->factsRequested[index] |= details;
                }
                std::erase_if(pendingJob.facts, [&](const auto& pair) {
                  return pendingJob.forcedRequests.contains(pair.first);
                });
                if (pendingJob.facts.empty()) {
                  return;
                }
              }
              for (const auto& [index, entry] : pendingJob.facts) {
                std::erase(state->factsOrder, index);
                state->factsOrder.push_back(index);
              }
              while (state->factsOrder.size() > 1024) {
                state->factsOrder.pop_front();
              }
              std::unordered_map<std::size_t, DirectoryEntry> fresh;
              for (auto& [index, entry] : pendingJob.facts) {
                state->retainMedia(entry);
                const auto icon = state->iconOverrides.find(entry.name);
                if (icon != state->iconOverrides.end() && (entry.symlink || entry.type == FileType::Directory)) {
                  entry.icon = icon->second;
                }
                fresh.emplace(index, std::move(entry));
              }
              std::vector<std::pair<std::size_t, DirectoryEntry>> retained;
              retained.reserve(state->factsOrder.size());
              for (const auto index : state->factsOrder) {
                if (auto found = fresh.find(index); found != fresh.end()) {
                  retained.emplace_back(index, std::move(found->second));
                } else if (const auto* entry = state->snapshot.entries.known(index)) {
                  retained.emplace_back(index, *entry);
                }
              }
              state->snapshot.entries = state->snapshot.entries.withFacts(std::move(retained));
              state->identities.rebase(state->snapshot.entries);
              state->notify();
            }
            // The observer can navigate, replace the scan or destroy its session.
            if (state->scan == request->scan) {
              state->prepareFacts();
              state->prepareMedia();
            }
          }
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    g_task_set_task_data(task, job.release(), [](gpointer data) { delete static_cast<Job*>(data); });
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& pendingJob = *static_cast<Job*>(data);
      FileIconPool iconNames;
      const auto path = pendingJob.folder->nativePath();
      iconNames.setLocalFolder(path ? path->c_str() : nullptr);
      for (const auto& [index, details] : pendingJob.requests) {
        if (g_cancellable_is_cancelled(cancellable) != FALSE) {
          break;
        }
        const auto brief = pendingJob.entries.brief(index);
        const auto file = gioFile(pendingJob.folder->child(std::string(brief.name)));
        const auto attributes = browseAttributes(details, pendingJob.network);
        const GioPtr<GFileInfo> info(
            g_file_query_info(file.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, nullptr)
        );
        DirectoryEntry entry;
        if (info) {
          entry = readEntry(info.get(), pendingJob.folder, iconNames, true, false);
        } else {
          entry.place = EntryPlace::inFolder(pendingJob.folder);
          entry.name = brief.name;
          entry.setDisplayName(std::string(brief.displayName));
          entry.type = brief.type;
          entry.symlink = brief.symlink;
          entry.hidden = brief.hidden;
        }
        entry.id = brief.id;
        entry.metadataPending = false;
        entry.metadataFailed = !info;
        entry.queriedDetails = info ? details : EntryDetails::All;
        pendingJob.facts.emplace_back(index, std::move(entry));
      }
      std::vector<std::size_t> rows;
      rows.reserve(pendingJob.requests.size());
      for (const auto& [index, details] : pendingJob.requests) {
        rows.push_back(index);
      }
      pendingJob.validation = validateCatalogueRows(*pendingJob.entries.catalogue(), rows, cancellable);
      if (pendingJob.validation.unavailable) {
        for (auto& [index, entry] : pendingJob.facts) {
          entry.metadataFailed = true;
          entry.queriedDetails = EntryDetails::All;
        }
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  void requestMedia(std::size_t index, std::uint64_t id) {
    if (!mediaFacts || mediaRequested.size() >= 1024) {
      return;
    }
    const auto* known = snapshot.entries.known(index);
    if (known && (known->metadataFailed || (known->queriedDetails & EntryDetails::Media) != 0)) {
      return;
    }
    mediaRequested[index] = id;
    queueMedia();
  }

  void queueMedia() {
    if (mediaRequested.empty() || mediaIdle != 0 || mediaRunning) {
      return;
    }
    mediaIdle = g_idle_add_full(
        G_PRIORITY_DEFAULT_IDLE,
        [](gpointer data) -> gboolean {
          if (const auto state = static_cast<std::weak_ptr<State>*>(data)->lock()) {
            state->mediaIdle = 0;
            state->prepareMedia();
          }
          return G_SOURCE_REMOVE;
        },
        new std::weak_ptr<State>(weak_from_this()),
        [](gpointer data) { delete static_cast<std::weak_ptr<State>*>(data); }
    );
  }

  void prepareMedia() {
    // Churn and rescans must not gate probing: the probe revalidates the file's stamps and publication
    // revalidates by name, so batches build and publish through both.
    if (mediaRunning || mediaRequested.empty() || snapshot.status != DirectoryStatus::Ready || !snapshot.location) {
      return;
    }
    const GString folderPath(g_file_get_path(gioFile(*snapshot.location).get()));
    const bool local = folderPath != nullptr;
    auto job =
        std::make_unique<MediaJob>(local ? folderPath.get() : "", std::vector<MediaRow>{}, mediaFacts, mediaCancel);
    std::unordered_map<std::size_t, std::uint64_t> waiting;
    while (!mediaRequested.empty() && job->rows.size() < kMediaBatch) {
      const auto found = mediaRequested.begin();
      const auto [index, id] = *found;
      mediaRequested.erase(found);
      if (index >= snapshot.entries.size() || snapshot.entries.brief(index).id != id) {
        continue;
      }
      const auto* known = snapshot.entries.known(index);
      if (!known) {
        // A catalogue row waits for its basic facts to name its content type.
        waiting.emplace(index, id);
        continue;
      }
      if ((known->queriedDetails & EntryDetails::Media) != 0) {
        continue;
      }
      MediaRow row;
      row.name = known->name;
      row.stamp = MediaFact::stampOf(*known);
      row.eligible = local && hasMedia(*known);
      if (const auto pending = mediaPending.find(row.name);
          pending != mediaPending.end() && pending->second.sameStamp(row.stamp)) {
        continue;
      }
      if (const auto cached = mediaByName.find(row.name);
          row.eligible && cached != mediaByName.end() && cached->second.sameStamp(row.stamp)) {
        row.stamp.facts = cached->second.facts;
      }
      job->rows.push_back(std::move(row));
    }
    for (const auto& [index, id] : waiting) {
      mediaRequested.emplace(index, id);
    }
    if (job->rows.empty()) {
      return;
    }
    const bool probes =
        std::ranges::any_of(job->rows, [](const MediaRow& row) { return row.eligible && !row.stamp.facts; });
    if (!probes) {
      mediaRead(*job);
      return;
    }
    mediaRunning = true;
    auto* task = g_task_new(
        nullptr, gioCancellable(mediaCancel),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          auto& pendingJob = *static_cast<MediaJob*>(g_task_get_task_data(G_TASK(result)));
          // stopMedia() replaces the token; rescans keep it and let in-flight probes publish.
          if (const auto state = request->state.lock();
              state && gioCancellable(state->mediaCancel) == g_task_get_cancellable(G_TASK(result))) {
            state->mediaRead(pendingJob);
          }
        },
        new Request{.state = weak_from_this(), .scan = {}}
    );
    g_task_set_task_data(task, job.release(), [](gpointer data) { delete static_cast<MediaJob*>(data); });
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& pendingJob = *static_cast<MediaJob*>(data);
      const std::string_view separator = pendingJob.folder.ends_with('/') ? "" : "/";
      // The icon pass's filesystem check: network folders answer completed unknowns without probing.
      const bool isNetwork = networkFilesystem(pendingJob.folder);
      for (auto& row : pendingJob.rows) {
        if (g_cancellable_is_cancelled(cancellable) != FALSE) {
          break;
        }
        if (!isNetwork && row.eligible && !row.stamp.facts) {
          auto facts = pendingJob.probe(
              std::string(pendingJob.folder).append(separator).append(row.name), *row.stamp.contentType,
              pendingJob.cancel
          );
          if (facts != EntryMedia{}) {
            row.stamp.facts = std::make_shared<const EntryMedia>(std::move(facts));
          }
        }
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  static bool hasMedia(const DirectoryEntry& entry) {
    const std::string_view type = entry.contentType.value_or("");
    return !entry.metadataFailed
        && !entry.symlink
        && entry.type == FileType::Regular
        && (type.starts_with("image/") || type.starts_with("video/") || type.starts_with("audio/"));
  }

  static void applyMedia(DirectoryEntry& entry, const std::shared_ptr<const EntryMedia>& facts) {
    entry.media = facts;
    entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails | EntryDetails::Media);
  }

  // Answers a freshly read entry that needs no probe, so unchanged files keep their facts across rescans and changed
  // ones are probed again. Pinned by testMediaFactsLifecycle.
  void retainMedia(DirectoryEntry& entry) const {
    if (!mediaFacts) {
      return;
    }
    // A forced catalogue query carries over the bits of the facts it replaces.
    entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails & ~EntryDetails::Media);
    if (!hasMedia(entry)) {
      applyMedia(entry, nullptr);
    } else if (
        const auto cached = mediaByName.find(entry.name);
        cached != mediaByName.end() && cached->second.sameStamp(MediaFact::stampOf(entry))
    ) {
      applyMedia(entry, cached->second.facts);
    }
  }

  // Abandons every request and probe; the replaced token marks their completions as stale.
  void stopMedia() {
    mediaCancel.cancel();
    mediaCancel = CancelToken();
    if (mediaIdle != 0) {
      g_source_remove(std::exchange(mediaIdle, 0));
    }
    if (mediaPublishTimer != 0) {
      g_source_remove(std::exchange(mediaPublishTimer, 0));
    }
    mediaRequested.clear();
    mediaPending.clear();
    mediaPublishInterval = kMediaPublishInterval;
    mediaPublished = false;
    mediaRunning = false;
  }

  void mediaRead(MediaJob& job) {
    mediaRunning = false;
    // Publication matches by name and stamp; rescans reorder the listing, so completed batches accumulate until a
    // coalesced publish runs.
    for (const auto& row : job.rows) {
      // Empty answers finish this listing but must retry after refresh (testMediaFactsLifecycle).
      if (row.stamp.facts) {
        mediaByName.insert_or_assign(row.name, row.stamp);
      }
      mediaPending.insert_or_assign(row.name, row.stamp);
    }
    const bool more = !mediaRequested.empty();
    queueMedia();
    if (!more || (!mediaPublished && !mediaPending.empty())) {
      publishMedia();
      if (!more) {
        mediaPublishInterval = kMediaPublishInterval;
        mediaPublished = false;
      }
    } else {
      scheduleMediaPublish();
    }
  }

  void publishMedia() {
    if (mediaPublishTimer != 0) {
      g_source_remove(std::exchange(mediaPublishTimer, 0));
    }
    if (mediaPending.empty()) {
      return;
    }
    mediaPublished = true;
    const bool catalogue = snapshot.entries.isCatalogue();
    const auto matchingRow = [&](const DirectoryEntry& entry) -> const MediaFact* {
      const auto found = mediaPending.find(entry.name);
      // Even a blank answer can mask a replacement file (testPendingMediaReplacement).
      return found != mediaPending.end() && found->second.sameStamp(MediaFact::stampOf(entry)) ? &found->second
                                                                                               : nullptr;
    };
    bool touched = false;
    if (catalogue) {
      std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
      for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
        if (const auto* known = snapshot.entries.known(i)) {
          auto entry = *known;
          if (const auto* row = matchingRow(entry)) {
            applyMedia(entry, row->facts);
            touched = true;
          }
          facts.emplace_back(i, std::move(entry));
        }
      }
      if (touched) {
        snapshot.entries = snapshot.entries.withFacts(std::move(facts));
      }
    } else {
      std::vector<DirectoryEntry> entries(snapshot.entries.begin(), snapshot.entries.end());
      for (auto& entry : entries) {
        if (const auto* row = matchingRow(entry)) {
          applyMedia(entry, row->facts);
          touched = true;
        }
      }
      if (touched) {
        snapshot.entries = std::move(entries);
      }
    }
    mediaPending.clear();
    if (touched) {
      identities.rebase(snapshot.entries);
      notify();
    }
  }

  void scheduleMediaPublish() {
    if (mediaPublishTimer != 0 || mediaPending.empty()) {
      return;
    }
    mediaPublishTimer = g_timeout_add_full(
        G_PRIORITY_DEFAULT_IDLE, static_cast<guint>(mediaPublishInterval.count()),
        [](gpointer data) -> gboolean {
          if (const auto state = static_cast<std::weak_ptr<State>*>(data)->lock()) {
            state->mediaPublishTimer = 0;
            state->publishMedia();
          }
          return G_SOURCE_REMOVE;
        },
        new std::weak_ptr<State>(weak_from_this()),
        [](gpointer data) { delete static_cast<std::weak_ptr<State>*>(data); }
    );
    mediaPublishInterval = std::min(2 * mediaPublishInterval, kMaxMediaPublishInterval);
  }

  DirectorySnapshot withSearchMedia(DirectorySnapshot search) const {
    // Results arrive already answered; only probed facts are worth copying them for.
    if (!snapshot.location || mediaByName.empty()) {
      return search;
    }
    const auto folder = *snapshot.location;
    std::unordered_map<std::string_view, const DirectoryEntry*, NameHash, std::equal_to<>> listed;
    for (std::size_t index = 0; index < snapshot.entries.size(); ++index) {
      if (const auto* known = snapshot.entries.known(index)) {
        listed.emplace(known->name, known);
      }
    }
    auto entries = std::vector<DirectoryEntry>(search.entries.begin(), search.entries.end());
    for (auto& entry : entries) {
      entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails | EntryDetails::Media);
      const auto found = entry.location().parent() == folder ? listed.find(entry.name) : listed.end();
      const auto* known = found != listed.end() ? found->second : nullptr;
      if (known
          && known->media
          && known->type == entry.type
          && known->size == entry.size
          && known->modifiedSeconds == entry.modifiedSeconds) {
        entry.media = known->media;
      }
    }
    search.entries = std::move(entries);
    return search;
  }

  // Row indices still refer to the published catalogue until a different listing replaces it.
  void requeueFacts() {
    for (const auto& [index, details] : scan->factsInFlight) {
      factsRequested[index] |= details;
      factsForced.insert(index);
    }
    scan->factsInFlight.clear();
  }

  void stopScan(bool preserveFacts = false) {
    if (scan) {
      scan->preparation.cancel();
    }
    ++patchSerial;
    patchRunning = false;
    if (patchCancellable) {
      g_cancellable_cancel(patchCancellable.get());
      patchCancellable.reset();
    }
    if (factsIdle != 0) {
      g_source_remove(std::exchange(factsIdle, 0));
    }
    if (!preserveFacts) {
      factsRequested.clear();
      factsForced.clear();
      factsOrder.clear();
    } else if (scan) {
      requeueFacts();
    }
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
    stopMedia();
    if (monitorToken) {
      monitorToken->cancel();
    }
    monitorPending = false;
    if (monitor) {
      g_file_monitor_cancel(monitor.get());
      monitor.reset();
    }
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
    if (patchRunning) {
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

  void monitorChanged(GFile* file, GFile* other, GFileMonitorEvent event) {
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

  void connectMonitor() {
    g_signal_connect(
        monitor.get(), "changed",
        G_CALLBACK(+[](GFileMonitor*, GFile* file, GFile* other, GFileMonitorEvent event, gpointer data) {
          const auto state = static_cast<State*>(data)->shared_from_this();
          state->monitorChanged(file, other, event);
        }),
        this
    );
  }
  void watch() {
    if (monitorPending) {
      return;
    }
    const auto file = gioFile(*snapshot.location);
    // Non-native providers that support change monitors are attached asynchronously on a worker.
    if (supportsProviderMonitor(*snapshot.location)) {
      monitorPending = true;
      monitorToken = CancelToken{};
      runJob<GioPtr<GFileMonitor>>(
          *monitorToken,
          [file = gioFile(*snapshot.location), token = *monitorToken] {
            GError* error = nullptr;
            GioPtr<GFileMonitor> result(
                g_file_monitor_directory(file.get(), G_FILE_MONITOR_WATCH_MOVES, gioCancellable(token), &error)
            );
            if (const GErrorPtr owned(error); owned) {
              throw FileErrorException(fileError(*owned));
            }
            return result;
          },
          [weak = weak_from_this(), token = *monitorToken](JobResult<GioPtr<GFileMonitor>> result) {
            if (const auto owner = weak.lock(); owner && !token.cancelled()) {
              owner->monitorPending = false;
              if (result && *result) {
                owner->monitor = std::move(*result);
                owner->connectMonitor();
                // Cover changes between the initial enumeration and monitor attachment.
                owner->dirty = true;
                if (!owner->scan || !owner->scan->enumerating) {
                  owner->schedule();
                }
              } else {
                owner->snapshot.monitorError = !result && result.error().kind != FileErrorKind::Unsupported
                    ? result.error()
                    : owner->snapshot.location->isRecent()
                    ? FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.recent-unsupported")}
                    : owner->snapshot.location->isTrash()
                    ? FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.trash-refresh")}
                    : owner->snapshot.location->isNetworkDiscovery()
                    ? FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.network-unsupported")}
                    : FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.remote-unsupported")};
                owner->syncProbe();
              }
              owner->notify();
            } else if (result && *result) {
              g_file_monitor_cancel(result->get());
            }
          }
      );
      return;
    }
    if (!g_file_is_native(file.get())) {
      snapshot.monitorError = FileError{
          .kind = FileErrorKind::Unsupported,
          .message = snapshot.location->isTrash() ? i18n::tr("location.monitor.trash-refresh")
                                                  : i18n::tr("location.monitor.remote-unsupported")
      };
      return;
    }
    if (folderProbe.policy().skipLocalMonitor) {
      return;
    }
    GError* error = nullptr;
    monitor.reset(g_file_monitor_directory(file.get(), G_FILE_MONITOR_WATCH_MOVES, nullptr, &error));
    if (error != nullptr) {
      snapshot.monitorError = fileError(*error);
      g_error_free(error);
      return;
    }
    connectMonitor();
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
    scan->trash = snapshot.location->isTrash();
    const GString localPath(scan->local ? g_file_get_path(scan->parent.get()) : nullptr);
    scan->local = scan->local && localPath;
    icons.setLocalFolder(localPath.get());
    if (scan->local) {
      scan->path = localPath.get();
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
              if (state->monitor) {
                g_file_monitor_cancel(state->monitor.get());
                state->monitor.reset();
              }
              state->snapshot.monitorError =
                  FileError{FileErrorKind::Unsupported, i18n::tr("location.monitor.network-refresh")};
            } else if (!state->monitor) {
              state->watch();
            }
            state->queryMetadata();
            state->listNatively();
          }
      );
    } else {
      if (!monitor) {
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
    if (!listing.uncertain.empty()) {
      keepSniffedTypes(listing);
    }
    scan->entries = std::move(listing.entries);
    collectLinks();
    const auto listedScan = scan;
    const bool accepted = listing.limited
        ? complete(FileError{FileErrorKind::Unsupported, i18n::tr("location.listing.tree-limit")})
        : complete(std::nullopt);
    if (!accepted || scan != listedScan || snapshot.error) {
      return;
    }
    // An unchanged listing may have interrupted an unfinished content or link pass.
    if (!scan->sniff->empty()) {
      sniffContents();
    }
    if (!scan->links->empty()) {
      resolveLinks();
    }
  }

  // The listing never follows links. Until resolveLinks() checks them, a link keeps its published target kind.
  void collectLinks() {
    auto links = std::make_shared<std::vector<std::pair<std::size_t, std::string>>>();
    const auto add = [&](std::size_t index, std::string_view name) {
      links->emplace_back(index, name);
      const bool known = directoryLinkNames.contains(name);
      if (known) {
        scan->directoryLinks.insert(index);
      }
      return known;
    };
    if (scan->catalogue) {
      for (std::size_t i = 0; i < scan->catalogue->items.size(); ++i) {
        if (scan->catalogue->items[i].symlink) {
          add(i, scan->catalogue->brief(i).name);
        }
      }
    } else {
      for (std::size_t i = 0; i < scan->entries.size(); ++i) {
        auto& entry = scan->entries[i];
        if (entry.symlink) {
          entry.setLinksToDirectory(add(i, entry.name));
        }
      }
    }
    scan->links = std::move(links);
  }

  // Follows the published links on a shared link worker; see BlockingWorkers::links().
  void resolveLinks() {
    BlockingWorkers::links().run([weak = weak_from_this(), listed = scan, pass = ++scan->linkPass] {
      const auto state = weak.lock();
      if (!state
          || state->scan != listed
          || listed->linkPass != pass
          || g_cancellable_is_cancelled(listed->cancellable.get()) != FALSE) {
        return false;
      }
      state->followLinks();
      return true;
    });
  }

  void followLinks() {
    struct Job {
      std::string folder;
      std::shared_ptr<const std::vector<std::pair<std::size_t, std::string>>> links;
      LinkTargetCheck linksToDirectory;
      std::unordered_set<std::size_t> directoryLinks;
      std::vector<std::pair<std::string, FileIconSource>> icons;
      std::uint64_t pass = 0;
      bool complete = false;
    };
    auto* task = g_task_new(
        nullptr, scan->cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          BlockingWorkers::links().finished();
          auto& job = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock();
              state && state->scan == request->scan && job.pass == request->scan->linkPass && job.complete) {
            state->linksFollowed(std::move(job.directoryLinks), std::move(job.icons));
          }
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    g_task_set_task_data(
        task,
        new Job{
            .folder = scan->path,
            .links = scan->links,
            .linksToDirectory = linksToDirectory,
            .directoryLinks = {},
            .icons = {},
            .pass = scan->linkPass,
            .complete = false
        },
        [](gpointer data) { delete static_cast<Job*>(data); }
    );
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& job = *static_cast<Job*>(data);
      const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
      // Over the network every target icon would cost requests; such links keep their listing's icons.
      const bool readIcons = !networkFilesystem(job.folder);
      const auto mounts = configuredSystemMounts();
      const auto mounted = mounts.empty() ? std::vector<MountedFilesystem>{} : readMountedFilesystems();
      job.complete = true;
      for (const auto& [index, name] : *job.links) {
        if (g_cancellable_is_cancelled(cancellable) != FALSE) {
          job.complete = false;
          break;
        }
        const auto path = std::string(job.folder).append(separator).append(name);
        // Following a link strictly inside an idle automount would activate it just by listing this folder.
        if (!mounts.empty() && symlinkEntersUnmountedAutomount(path, mounts, mounted)) {
          continue;
        }
        if (job.linksToDirectory(path)) {
          job.directoryLinks.insert(index);
        }
        // The target just answered, so following it again for its icon does not risk a second hung worker.
        if (readIcons) {
          if (auto icon = linkTargetIcon(path, mounts)) {
            job.icons.emplace_back(name, std::move(*icon));
          }
        }
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  void linksFollowed(
      std::unordered_set<std::size_t> directoryLinks, std::vector<std::pair<std::string, FileIconSource>> read
  ) {
    if (updatesDeferred) {
      bool changedWhileDeferred = directoryLinks != scan->directoryLinks;
      if (!changedWhileDeferred) {
        std::unordered_set<std::string_view> withIcon;
        for (const auto& [name, source] : read) {
          withIcon.insert(name);
          const auto existing = iconOverrides.find(name);
          if (existing == iconOverrides.end() || !existing->second || *existing->second != source) {
            changedWhileDeferred = true;
            break;
          }
        }
        if (!changedWhileDeferred) {
          for (const auto& [index, name] : *scan->links) {
            if (!withIcon.contains(name) && iconOverrides.contains(name)) {
              changedWhileDeferred = true;
              break;
            }
          }
        }
      }
      if (changedWhileDeferred) {
        deferredRefresh = true;
      }
      return;
    }
    directoryLinkNames.clear();
    for (const auto& [index, name] : *scan->links) {
      if (directoryLinks.contains(index)) {
        directoryLinkNames.emplace(name);
      }
    }
    if (directoryLinks != scan->directoryLinks) {
      scan->directoryLinks = std::move(directoryLinks);
      snapshot.entries = snapshot.entries.withDirectoryLinks(scan->directoryLinks);
      identities.rebase(snapshot.entries);
      notify();
    }
    std::unordered_set<std::string, NameHash, std::equal_to<>> onChange;
    std::unordered_set<std::string, NameHash, std::equal_to<>> withIcon;
    for (auto& [name, source] : read) {
      withIcon.insert(name);
      setIconOverride(std::move(name), std::move(source), onChange);
    }
    // This pass owns the links' icons: those it found none for, a dangling link's, go.
    for (const auto& [index, name] : *scan->links) {
      if (!withIcon.contains(name) && iconOverrides.erase(name) != 0) {
        onChange.insert(name);
      }
    }
    if (!onChange.empty()) {
      applyIcons(onChange);
    }
  }

  // Folders get their icons from the icon pass; until it runs, folders and links keep the previous passes'.
  void collectIconCandidates() {
    auto candidates = std::make_shared<std::vector<std::string>>();
    if (scan->catalogue) {
      for (std::size_t i = 0; i < scan->catalogue->items.size(); ++i) {
        const auto brief = scan->catalogue->brief(i);
        if (!brief.symlink && brief.type == FileType::Directory) {
          candidates->emplace_back(brief.name);
        }
      }
    } else {
      for (auto& entry : scan->entries) {
        if (!entry.symlink && entry.type == FileType::Directory) {
          candidates->emplace_back(entry.name);
        }
        const auto icon = iconOverrides.find(entry.name);
        if (icon != iconOverrides.end() && (entry.symlink || entry.type == FileType::Directory)) {
          entry.icon = icon->second;
        }
      }
    }
    scan->iconCandidates = std::move(candidates);
  }

  // Reads custom folder icons on a shared link worker; see BlockingWorkers::links().
  void resolveIcons() {
    BlockingWorkers::links().run([weak = weak_from_this(), listed = scan] {
      const auto state = weak.lock();
      if (!state || state->scan != listed || g_cancellable_is_cancelled(listed->cancellable.get()) != FALSE) {
        return false;
      }
      state->readIcons();
      return true;
    });
  }

  void readIcons() {
    struct Job {
      std::string folder;
      std::shared_ptr<const std::vector<std::string>> candidates;
      std::size_t begin = 0;
      std::chrono::milliseconds interval{0};
      std::size_t end = 0;
      std::vector<std::pair<std::string, FileIconSource>> icons;
      bool complete = false;
    };
    auto* task = g_task_new(
        nullptr, scan->cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          BlockingWorkers::links().finished();
          auto& job = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock(); state && state->scan == request->scan && job.complete) {
            state->iconsRead(job.end, std::move(job.icons));
          }
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    g_task_set_task_data(
        task,
        new Job{
            .folder = scan->path,
            .candidates = scan->iconCandidates,
            .begin = scan->iconsChecked,
            .interval = std::exchange(scan->iconInterval, std::min(2 * scan->iconInterval, kMaxIconSliceInterval)),
            .end = scan->iconsChecked,
            .icons = {},
            .complete = false
        },
        [](gpointer data) { delete static_cast<Job*>(data); }
    );
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& job = *static_cast<Job*>(data);
      job.complete = true;
      // Over the network every folder would cost requests; such folders keep their listing's icons.
      if (job.begin == 0 && networkFilesystem(job.folder)) {
        job.end = job.candidates->size();
        g_task_return_boolean(workerTask, TRUE);
        return;
      }
      const auto mounts = configuredSystemMounts();
      const auto deadline = std::chrono::steady_clock::now() + job.interval;
      const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
      for (job.end = job.begin; job.end < job.candidates->size(); ++job.end) {
        if (g_cancellable_is_cancelled(cancellable) != FALSE) {
          job.complete = false;
          break;
        }
        if (job.end > job.begin
            && (job.end - job.begin >= kIconSliceEntries || std::chrono::steady_clock::now() >= deadline)) {
          break;
        }
        const auto& name = (*job.candidates)[job.end];
        const auto path = std::string(job.folder).append(separator).append(name);
        // Opening .directory inside a configured automount would activate it while browsing its parent.
        if (automountFor(Location::fromPath(path), mounts)) {
          continue;
        }
        if (auto icon = customFolderIcon(path)) {
          job.icons.emplace_back(name, std::move(*icon));
        }
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  // Shares `source` between entries with equal icons, as the listing's own icons do, and records a changed name.
  void setIconOverride(
      std::string name, FileIconSource source, std::unordered_set<std::string, NameHash, std::equal_to<>>& onChange
  ) {
    auto found = std::ranges::find_if(scan->iconShared, [&](const auto& icon) { return *icon == source; });
    if (found == scan->iconShared.end()) {
      scan->iconShared.push_back(std::make_shared<const FileIconSource>(std::move(source)));
      found = std::prev(scan->iconShared.end());
    }
    auto [previous, inserted] = iconOverrides.try_emplace(name, *found);
    if (inserted || !sameIcon(previous->second, *found)) {
      previous->second = *found;
      onChange.insert(std::move(name));
    }
  }

  // Applies one slice of the icon pass: its icons at once, and once the pass is done, the removal of icons whose
  // folders no longer set one. Links' icons are linksFollowed()'s. A pass that isn't done queues its next slice.
  void iconsRead(std::size_t end, std::vector<std::pair<std::string, FileIconSource>> read) {
    std::unordered_set<std::string, NameHash, std::equal_to<>> onChange;
    for (auto& [name, source] : read) {
      scan->iconNames.insert(name);
      setIconOverride(std::move(name), std::move(source), onChange);
    }
    scan->iconsChecked = end;
    const bool done = end >= scan->iconCandidates->size();
    if (done) {
      std::unordered_set<std::string_view> links;
      for (const auto& [index, name] : *scan->links) {
        links.insert(name);
      }
      for (auto it = iconOverrides.begin(); it != iconOverrides.end();) {
        if (scan->iconNames.contains(it->first) || links.contains(it->first)) {
          ++it;
        } else {
          onChange.insert(it->first);
          it = iconOverrides.erase(it);
        }
      }
    }
    const auto current = scan;
    if (!onChange.empty()) {
      applyIcons(onChange);
    }
    // The observer may have navigated away.
    if (!done && scan == current) {
      resolveIcons();
    }
  }

  // The icon `entry` shows: its override, or the one its listing derives from its type.
  SharedFileIcon iconFor(const DirectoryEntry& entry) {
    if (const auto icon = iconOverrides.find(entry.name); icon != iconOverrides.end()) {
      return icon->second;
    }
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

  void applyIcons(const std::unordered_set<std::string, NameHash, std::equal_to<>>& names) {
    bool touched = false;
    if (snapshot.entries.isCatalogue()) {
      // Rows without facts yet take their icon when their facts arrive.
      std::vector<std::pair<std::size_t, DirectoryEntry>> facts;
      for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
        if (const auto* known = snapshot.entries.known(i)) {
          auto entry = *known;
          if (names.contains(entry.name)) {
            entry.icon = iconFor(entry);
            touched = true;
          }
          facts.emplace_back(i, std::move(entry));
        }
      }
      if (touched) {
        snapshot.entries = snapshot.entries.withFacts(std::move(facts));
      }
    } else {
      if (std::ranges::none_of(names, [this](const auto& name) { return identities.findIndex(name).has_value(); })) {
        return;
      }
      std::vector<DirectoryEntry> entries(snapshot.entries.begin(), snapshot.entries.end());
      for (auto& entry : entries) {
        if (names.contains(entry.name)) {
          entry.icon = iconFor(entry);
          touched = true;
        }
      }
      if (touched) {
        snapshot.entries = std::move(entries);
      }
    }
    if (touched) {
      identities.rebase(snapshot.entries);
      notify();
    }
  }

  // Uncertain entries reuse the published type of an unchanged file; the others wait for sniffContents().
  void keepSniffedTypes(NativeListing& listing) {
    std::unordered_map<std::string_view, const DirectoryEntry*> previous;
    previous.reserve(
        snapshot.entries.isCatalogue() ? std::min<std::size_t>(snapshot.entries.size(), 1024) : snapshot.entries.size()
    );
    for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
      if (const auto* entry = snapshot.entries.known(i)) {
        previous.emplace(entry->name, entry);
      }
    }
    auto names = std::make_shared<std::vector<std::string>>();
    for (const auto index : listing.uncertain) {
      auto& entry = listing.entries[index];
      const auto found = previous.find(entry.name);
      if (found != previous.end()
          && !unsniffed.contains(entry.name)
          && found->second->type == entry.type
          && found->second->size == entry.size
          && found->second->modifiedSeconds == entry.modifiedSeconds
          && found->second->contentRevision == entry.contentRevision) {
        entry.contentType = found->second->contentType;
        entry.icon = found->second->icon;
      } else {
        names->push_back(entry.name);
      }
    }
    scan->sniff = std::move(names);
  }

  // Reads the contents of uncertain entries on a worker, publishing GIO's sniffed types about every 100 ms.
  void sniffContents() {
    struct Job {
      std::string folder;
      std::shared_ptr<const std::vector<std::string>> names;
      std::size_t begin = 0;
      std::chrono::milliseconds interval{0};
      std::vector<std::optional<std::string>> types;
    };
    auto* task = g_task_new(
        nullptr, scan->cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<Request> request(static_cast<Request*>(data));
          auto& job = *static_cast<Job*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock(); state && state->scan == request->scan) {
            state->sniffed(job.begin, job.types);
          }
        },
        new Request{.state = weak_from_this(), .scan = scan}
    );
    g_task_set_task_data(
        task,
        new Job{
            .folder = scan->path,
            .names = scan->sniff,
            .begin = scan->sniffed,
            .interval = std::exchange(scan->sniffInterval, std::min(2 * scan->sniffInterval, kMaxSniffPublishInterval)),
            .types = {}
        },
        [](gpointer data) { delete static_cast<Job*>(data); }
    );
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& job = *static_cast<Job*>(data);
      const auto deadline = std::chrono::steady_clock::now() + job.interval;
      const std::string_view separator = job.folder.ends_with('/') ? "" : "/";
      for (auto i = job.begin; i < job.names->size() && g_cancellable_is_cancelled(cancellable) == FALSE; ++i) {
        job.types.push_back(sniffContentType(std::string(job.folder).append(separator).append((*job.names)[i])));
        if (std::chrono::steady_clock::now() >= deadline) {
          break;
        }
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
  }

  void sniffed(std::size_t begin, const std::vector<std::optional<std::string>>& types) {
    std::unordered_map<std::string_view, const std::string*> found;
    for (std::size_t i = 0; i < types.size(); ++i) {
      const auto& name = (*scan->sniff)[begin + i];
      unsniffed.erase(name);
      if (types[i]) {
        found.emplace(name, &*types[i]);
      }
    }
    std::vector<std::pair<std::size_t, const std::string*>> updates;
    if (!found.empty()) {
      updates.reserve(found.size());
      for (const auto& [name, newType] : found) {
        if (const auto idx = identities.findIndex(name); idx && *idx < snapshot.entries.size()) {
          const auto* existing = snapshot.entries.known(*idx);
          if (existing && (!existing->contentType || *existing->contentType != *newType)) {
            updates.emplace_back(*idx, newType);
          }
        }
      }
    }
    const bool onChange = !updates.empty();
    const auto current = scan;
    current->sniffed = begin + types.size();
    const bool done = types.empty() || current->sniffed >= current->sniff->size();
    if (onChange || done) {
      if (onChange) {
        std::vector<DirectoryEntry> entries(snapshot.entries.begin(), snapshot.entries.end());
        for (const auto& [idx, newType] : updates) {
          auto& entry = entries[idx];
          entry.contentType = InternedText(*newType);
          // The guessed type decided whether to probe.
          entry.media = nullptr;
          entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails & ~EntryDetails::Media);
          entry.icon = icons.getLocal(entry.name.c_str(), G_FILE_TYPE_REGULAR, newType->c_str(), *scan->folder);
        }
        snapshot.entries = std::move(entries);
        identities.rebase(snapshot.entries);
      }
      snapshot.contentTypesPending = !done;
      notify();
    }
    // The observer may have navigated away.
    if (!done && scan == current) {
      sniffContents();
    }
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
    std::string attributes = kAttributes;
    if (!scan->network) {
      attributes.append(kProbeAttributes);
    }
    if (!scan->local) {
      attributes.append(",").append(kIconAttribute).append(",").append(G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
    }
    if (scan->trash) {
      attributes.append(",").append(kTrashAttributes);
    }
    if (scan->folder->isRecent()) {
      attributes.append(",").append(kRecentModified);
    }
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
    if (error.kind != FileErrorKind::Unsupported || scan->local || scan->trash) {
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
    auto entry = readEntry(info, scan->folder, icons, scan->local, scan->trash);
    entry.id = identify(entry);
    retainMedia(entry);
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
        || patchRunning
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
          if (!matched.empty()) {
            forceRefreshFacts(matched);
          }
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

    patchRunning = true;
    const auto serial = ++patchSerial;
    patchCancellable.reset(g_cancellable_new());
    folderProbe.stop();

    struct PatchRequest {
      std::weak_ptr<State> state;
      std::shared_ptr<Scan> scan;
      std::uint64_t serial = 0;
      bool invalidateMetadata = false;
    };
    struct PatchJob {
      std::shared_ptr<const Location> folder;
      std::string localPath;
      std::vector<std::string> names;
      bool local = false;
      bool network = false;
      bool trash = false;
      std::optional<MountConfiguration> automountConfig;
      std::function<bool()> automountMountedCheck;
      bool fallbackToFull = false;
      bool unmounted = false;
      std::vector<DirectoryEntry> entries;
    };
    auto* task = g_task_new(
        nullptr, patchCancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
          const std::unique_ptr<PatchRequest> request(static_cast<PatchRequest*>(data));
          auto& job = *static_cast<PatchJob*>(g_task_get_task_data(G_TASK(result)));
          if (const auto state = request->state.lock();
              state && state->scan == request->scan && state->patchSerial == request->serial) {
            state->patchRunning = false;
            state->patchCancellable.reset();
            if (job.unmounted) {
              state->sawUnmounted = true;
              state->syncProbe();
              return;
            }
            if (state->updatesDeferred && state->snapshot.status == DirectoryStatus::Ready) {
              state->deferredRefresh = true;
              state->deferredInvalidateFacts = state->deferredInvalidateFacts || request->invalidateMetadata;
              return;
            }
            if (job.fallbackToFull) {
              state->begin(true, request->invalidateMetadata);
            } else {
              state->applyInPlacePatch(std::move(job.entries), request->invalidateMetadata);
            }
          }
        },
        new PatchRequest{
            .state = weak_from_this(), .scan = scan, .serial = serial, .invalidateMetadata = invalidateMetadata
        }
    );
    g_task_set_task_data(
        task,
        new PatchJob{
            .folder = scan->folder,
            .localPath = scan->path,
            .names = std::move(names),
            .local = scan->local,
            .network = scan->network || networkFs,
            .trash = scan->trash,
            .automountConfig = automount ? automountConfig : std::nullopt,
            .automountMountedCheck = automount ? folderProbe.policy().automountMountedCheck : std::function<bool()>{},
            .fallbackToFull = false,
            .unmounted = false,
            .entries = {}
        },
        [](gpointer data) { delete static_cast<PatchJob*>(data); }
    );
    g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancellable) {
      auto& job = *static_cast<PatchJob*>(data);
      const bool unmounted = job.automountMountedCheck
          ? !job.automountMountedCheck()
          : (job.automountConfig
             && mountState(*job.automountConfig, readMountedFilesystems()) != SystemMountState::Mounted);
      if (unmounted) {
        job.unmounted = true;
        g_task_return_boolean(workerTask, TRUE);
        return;
      }
      std::string attributes = kAttributes;
      if (!job.network) {
        attributes.append(kProbeAttributes);
      }
      if (!job.local) {
        attributes.append(",").append(kIconAttribute).append(",").append(G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
      }
      if (job.trash) {
        attributes.append(",").append(kTrashAttributes);
      }
      FileIconPool iconNames;
      if (job.local && !job.localPath.empty()) {
        iconNames.setLocalFolder(job.localPath.c_str());
      }
      job.entries.reserve(job.names.size());
      for (const auto& name : job.names) {
        if (g_cancellable_is_cancelled(cancellable) != FALSE) {
          g_task_return_boolean(workerTask, TRUE);
          return;
        }
        const auto child = gioFile(job.folder->child(name));
        GError* error = nullptr;
        const GioPtr<GFileInfo> info(
            g_file_query_info(child.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &error)
        );
        if (!info) {
          const bool cancelled = error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
          g_clear_error(&error);
          if (!cancelled) {
            job.fallbackToFull = true;
          }
          g_task_return_boolean(workerTask, TRUE);
          return;
        }
        job.entries.push_back(readEntry(info.get(), job.folder, iconNames, job.local, job.trash));
      }
      g_task_return_boolean(workerTask, TRUE);
    });
    g_object_unref(task);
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
      if (entry.type == FileType::Directory) {
        if (const auto icon = iconOverrides.find(entry.name); icon != iconOverrides.end()) {
          entry.icon = icon->second;
        }
      }
      retainMedia(entry);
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
      collectIconCandidates();
    }
    for (auto& entry : scan->entries) {
      retainMedia(entry);
    }
    auto nextEntries =
        scan->catalogue ? DirectoryEntries(std::move(*scan->catalogue)) : DirectoryEntries(std::move(scan->entries));
    // Native entries already carry the known link kinds; a catalogue keeps them in an overlay.
    if (nextEntries.isCatalogue() && !scan->directoryLinks.empty()) {
      nextEntries = nextEntries.withDirectoryLinks(scan->directoryLinks);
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
      if (scan->invalidateCatalogueFacts && snapshot.entries.isCatalogue() && !factsOrder.empty()) {
        std::vector<std::size_t> cached(factsOrder.begin(), factsOrder.end());
        forceRefreshFacts(cached);
      } else {
        scheduleFacts();
      }
      if (scan->invalidateCatalogueFacts && scan->local && !scan->network) {
        if (scan->iconCandidates->empty()) {
          iconsRead(0, {});
        } else {
          resolveIcons();
        }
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
    const bool acknowledgeAdditions = haveListing && monitor && !error;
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
    factsRequested.clear();
    factsForced.clear();
    factsOrder.clear();
    // Media facts for names the listing no longer contains are stale; the probe cache keeps only listed names.
    if (!mediaByName.empty()) {
      std::unordered_set<std::string_view, NameHash, std::equal_to<>> listed;
      listed.reserve(snapshot.entries.size());
      for (std::size_t i = 0; i < snapshot.entries.size(); ++i) {
        listed.insert(snapshot.entries.brief(i).name);
      }
      for (auto media = mediaByName.begin(); media != mediaByName.end();) {
        if (!listed.contains(std::string_view(media->first))) {
          media = mediaByName.erase(media);
        } else {
          ++media;
        }
      }
    }
    unsniffed = {scan->sniff->begin(), scan->sniff->end()};
    snapshot.contentTypesPending = !error && !scan->sniff->empty();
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
    queueMedia();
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
      if (scan->iconCandidates->empty()) {
        iconsRead(0, {}); // Nothing to read: drop the previous listing's icons.
      } else {
        resolveIcons();
      }
    }
    return true;
  }
};

luciole::DirectorySession::DirectorySession(
    std::size_t entryLimit, IdResolver resolveId, LinkTargetCheck linksToDirectory, MediaFactsCheck mediaFacts
)
    : m_state(std::make_shared<State>()) {
  m_state->entryLimit = entryLimit;
  m_state->resolveId = std::move(resolveId);
  m_state->linksToDirectory = linksToDirectory ? std::move(linksToDirectory) : [](const std::string& path) {
    return luciole::linksToDirectory(path);
  };
  m_state->mediaFacts = std::move(mediaFacts);
}

luciole::DirectorySession::~DirectorySession() {
  m_state->changed = {};
  m_state->stop();
}

void luciole::DirectorySession::open(const Location& location) {
  const auto state = m_state;
  state->stop();
  state->identities.clear();
  state->directoryLinkNames.clear();
  state->iconOverrides.clear();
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
  state->mediaByName.clear();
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
    if (!state->monitor) {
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
  if (!state->scan || state->scan->enumerating || state->scan->links->empty()) {
    return;
  }
  if (state->updatesDeferred) {
    state->deferredRefresh = true;
    return;
  }
  state->resolveLinks();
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
      || state->patchRunning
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
  return m_state->withSearchMedia(std::move(search));
}
