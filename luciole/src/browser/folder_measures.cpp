#include "browser/folder_measures.h"

#include "fs/session/folder_monitor.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <array>
#include <unordered_set>
#include <utility>

namespace {
  // Same containment check as DirectoryTree::releaseLocation.
  bool locationWithin(const std::string& uri, const luciole::Location& root) {
    const std::string& rootUri = root.uri();
    return uri == rootUri || uri.starts_with(rootUri + (rootUri.ends_with('/') ? "" : "/"));
  }

  bool measurable(const luciole::DirectoryEntry& entry) {
    if (entry.type != luciole::FileType::Directory || entry.symlink) {
      return false;
    }
    const auto location = entry.location();
    return location.isNative() && !location.isTrash();
  }
} // namespace

class luciole::FolderMeasures::Watch final : FolderMonitorHost {
public:
  Watch(FolderMeasures& owner, EntryId id, const Location& folder) : m_owner(owner), m_id(id) {
    // A folder that cannot be watched is measured again on a refresh.
    (void)m_monitor.start(folder);
  }
  ~Watch() { stopTimer(); }
  Watch(const Watch&) = delete;
  Watch& operator=(const Watch&) = delete;

  void setDuration(std::chrono::milliseconds duration) { m_duration = duration; }

private:
  void monitorChanged(GFile*, GFile*, GFileMonitorEvent event) override {
    if (event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED) {
      return;
    }
    // Waits until the folder is quiet, longer when measuring is expensive, so a busy folder is not read all the time.
    stopTimer();
    const auto delay = std::max(std::chrono::milliseconds(1000), 20 * m_duration);
    m_timer = g_timeout_add(
        static_cast<guint>(delay.count()),
        [](gpointer data) -> gboolean {
          auto* watch = static_cast<Watch*>(data);
          watch->m_timer = 0;
          watch->m_owner.watchedChanged(watch->m_id);
          return G_SOURCE_REMOVE;
        },
        this
    );
  }
  void monitorStarted(std::optional<FileError>) override {}
  void stopTimer() {
    if (m_timer != 0) {
      g_source_remove(std::exchange(m_timer, 0));
    }
  }

  FolderMeasures& m_owner;
  EntryId m_id;
  FolderMonitor m_monitor{*this};
  std::chrono::milliseconds m_duration{0};
  guint m_timer = 0;
};

luciole::FolderMeasures::FolderMeasures(
    DirectoryModel& model, FolderTotalsService::NetworkFilesystemCheck networkCheck, std::function<void()> resort,
    std::function<void()> changed, std::function<void(const Location&)> folderChanged
)
    : m_model(model), m_networkCheck(std::move(networkCheck)), m_resort(std::move(resort)),
      m_changed(std::move(changed)), m_folderChanged(std::move(folderChanged)), m_itemRules(currentRules()) {
  m_model.setFolderSizeLookup([this](EntryId id) -> std::optional<std::uint64_t> {
    const auto* totals = size(id);
    return sortsBySize() && totals && totals->phase == FolderTotalsPhase::Complete ? std::optional(totals->bytes)
                                                                                   : std::nullopt;
  });
  m_model.setFolderItemsLookup([this](EntryId id) -> std::optional<std::uint64_t> {
    const auto* count = items(id);
    return count ? std::optional(count->items) : std::nullopt;
  });
  for (std::size_t index = 0; index < m_sizeSlots.size(); ++index) {
    auto& service = m_sizeSlots[index].service;
    service.setChangedCallback([this, index] { sizeSlotChanged(index); });
    service.setNetworkFilesystemCheck(m_networkCheck);
    service.setSameDeviceOnly(true);
    service.setItemLimit(m_sizeLimit);
  }
}

luciole::FolderMeasures::~FolderMeasures() {
  m_lifetime.reset();
  cancelSort();
  m_model.setFolderSizeLookup({});
  m_model.setFolderItemsLookup({});
  cancelItems();
}

void luciole::FolderMeasures::watch(EntryId id, std::chrono::milliseconds duration) {
  // Far more than the rows in view, so binding them does not replace each other's watches.
  constexpr std::size_t kMaxWatches = 256;
  auto found = m_watches.find(id);
  if (found == m_watches.end()) {
    const auto* entry = m_model.entry(id);
    if (!entry) {
      return;
    }
    if (m_watches.size() >= kMaxWatches) {
      m_watches.clear();
    }
    found = m_watches.emplace(id, std::make_unique<Watch>(*this, id, entry->location())).first;
  }
  if (duration.count() > 0) {
    found->second->setDuration(duration);
  }
}

void luciole::FolderMeasures::watchedChanged(EntryId id) {
  const auto* entry = m_model.entry(id);
  if (!entry) {
    return;
  }
  const auto folder = entry->location();
  const auto folderChanged = m_folderChanged;
  const std::weak_ptr<int> lifetime = m_lifetime;
  m_sizes.erase(id);
  m_items.erase(id);
  for (auto& slot : m_sizeSlots) {
    if (slot.running && slot.id == id) {
      slot.id = 0;
      slot.service.cancel();
    }
  }
  // A running count may predate the change, and would be kept under the folder's new facts.
  if (m_itemsJob.running && m_itemsJob.id == id) {
    cancelItemsJob();
    pumpItems();
  }
  folderChanged(folder);
  if (!lifetime.expired()) {
    // The row, if it is in view, asks for its totals again.
    notify();
  }
}

void luciole::FolderMeasures::remeasure() {
  m_sizes.clear();
  m_items.clear();
  cancelItems();
  cancelSizes();
  requestSortSizes();
  requestSortItems();
  notify();
}

void luciole::FolderMeasures::projectionChanged() {
  const bool bySize = m_model.sort().field == SortField::Size;
  const bool byItems = m_model.sort().field == SortField::Items;
  const auto rowCount = m_model.rows().size();
  const bool grew = rowCount > m_sortRowCount;
  if (bySize && (!m_sortingBySize || grew)) {
    // A switch to Size, or a wider filter (hidden files shown), can list folders without a total.
    requestSortSizes();
  } else if (!bySize && m_sortingBySize) {
    // Bound rows queue themselves again on the next bind.
    m_sizeQueue.clear();
  }
  if (currentRules() != m_itemRules) {
    // Showing or hiding hidden or backup files changes what every folder holds.
    cancelItems();
    m_items.clear();
    m_itemRules = currentRules();
    requestSortItems();
  } else if (byItems && (!m_sortingByItems || grew)) {
    requestSortItems();
  } else if (!byItems && m_sortingByItems) {
    m_itemsQueue.clear();
  }
  m_sortingBySize = bySize;
  m_sortingByItems = byItems;
  m_sortRowCount = rowCount;
}

void luciole::FolderMeasures::listingPublished() {
  std::erase_if(m_watches, [this](const auto& item) { return m_model.entry(item.first) == nullptr; });
  const bool sizesDropped = syncSizes();
  const bool itemsDropped = syncItems();
  if (sizesDropped || itemsDropped) {
    // The snapshot was sorted by totals counted before these folders changed; they wait after the counted ones.
    m_resort();
  }
  m_sortingBySize = m_model.sort().field == SortField::Size;
  m_sortingByItems = m_model.sort().field == SortField::Items;
  m_sortRowCount = m_model.rows().size();
  requestSortSizes();
  requestSortItems();
}

void luciole::FolderMeasures::requestSize(EntryId id) {
  if (const auto found = m_sizes.find(id);
      found != m_sizes.end() && found->second.totals.phase == FolderTotalsPhase::Complete) {
    watch(id, found->second.duration);
  }
  const bool claimed = m_sizes.contains(id)
      || std::ranges::any_of(m_sizeSlots, [id](const SizeSlot& slot) { return slot.running && slot.id == id; });
  if (!m_sizesEnabled || claimed || (!m_sizeQueue.empty() && m_sizeQueue.back() == id)) {
    return;
  }
  // The queue runs newest first: a bound row moves ahead of folders queued for the sort.
  if (const auto queued = std::ranges::find(m_sizeQueue, id); queued != m_sizeQueue.end()) {
    m_sizeQueue.erase(queued);
  }
  m_sizeQueue.push_back(id);
  pumpSizes();
}

void luciole::FolderMeasures::setSizesEnabled(bool enabled) {
  if (enabled == m_sizesEnabled) {
    return;
  }
  m_sizesEnabled = enabled;
  if (enabled) {
    requestSortSizes();
  } else {
    cancelSizes();
  }
  // Sizes counted before the switch no longer order folders, and order them again once it is back on.
  m_resort();
  notify();
}

bool luciole::FolderMeasures::sortsBySize() const { return m_sizesEnabled && m_model.sort().field == SortField::Size; }

void luciole::FolderMeasures::setSizeLimit(std::size_t items) {
  if (items == m_sizeLimit) {
    return;
  }
  m_sizeLimit = items;
  for (auto& slot : m_sizeSlots) {
    slot.service.setItemLimit(items);
  }
  cancelSizes();
  m_sizes.clear();
  m_resort();
  requestSortSizes();
  notify();
}

const luciole::FolderTotalsSnapshot* luciole::FolderMeasures::size(EntryId id) const {
  const auto found = m_sizes.find(id);
  return found == m_sizes.end() ? nullptr : &found->second.totals;
}

void luciole::FolderMeasures::cancelSizes() {
  m_sizeQueue.clear();
  for (auto& slot : m_sizeSlots) {
    if (slot.running) {
      slot.id = 0;
      slot.service.cancel();
    }
  }
}

bool luciole::FolderMeasures::syncSizes() {
  bool resort = false;
  for (auto iterator = m_sizes.begin(); iterator != m_sizes.end();) {
    const auto* entry = m_model.entry(iterator->first);
    const auto& cached = iterator->second;
    if (!entry || (cached.etag && (!entry->etag() || *entry->etag() != *cached.etag))) {
      if (entry && cached.totals.phase == FolderTotalsPhase::Complete && m_model.visible(iterator->first)) {
        resort = true;
      }
      iterator = m_sizes.erase(iterator);
    } else {
      ++iterator;
    }
  }
  for (auto& slot : m_sizeSlots) {
    if (slot.running && slot.id != 0 && m_model.entry(slot.id) == nullptr) {
      slot.id = 0;
      slot.service.cancel();
    }
  }
  // Rows that left the listing (navigation, a filter) no longer wait for a walk.
  std::erase_if(m_sizeQueue, [this](EntryId id) { return !m_model.visible(id); });
  return resort;
}

void luciole::FolderMeasures::requestSortSizes() {
  if (!sortsBySize()) {
    return;
  }
  // Once every listed folder has its total, this is one cache lookup per row.
  std::vector<EntryId> wanted;
  for (const auto id : m_model.rows()) {
    if (m_sizes.contains(id)) {
      continue;
    }
    const auto* entry = m_model.knownEntry(id);
    if (entry && measurable(*entry)) {
      wanted.push_back(id);
    }
  }
  if (wanted.empty()) {
    return;
  }
  std::unordered_set<EntryId> claimed(m_sizeQueue.begin(), m_sizeQueue.end());
  for (const auto& slot : m_sizeSlots) {
    if (slot.running) {
      claimed.insert(slot.id);
    }
  }
  std::erase_if(wanted, [&](EntryId id) { return claimed.contains(id); });
  if (wanted.empty()) {
    return;
  }
  // Queued under the bound rows: the queue runs newest first.
  m_sizeQueue.insert(m_sizeQueue.begin(), wanted.begin(), wanted.end());
  pumpSizes();
}

void luciole::FolderMeasures::requestItems(EntryId id) {
  if (items(id) != nullptr) {
    watch(id);
  }
  const bool claimed = m_items.contains(id) || (m_itemsJob.running && m_itemsJob.id == id);
  if (claimed || (!m_itemsQueue.empty() && m_itemsQueue.back() == id)) {
    return;
  }
  // Newest first, as for sizes: a bound row moves ahead of folders queued for the sort.
  if (const auto queued = std::ranges::find(m_itemsQueue, id); queued != m_itemsQueue.end()) {
    m_itemsQueue.erase(queued);
  }
  m_itemsQueue.push_back(id);
  pumpItems();
}

const luciole::FolderItemCount* luciole::FolderMeasures::items(EntryId id) const {
  const auto found = m_items.find(id);
  return found == m_items.end() || !found->second.count ? nullptr : &*found->second.count;
}

luciole::FolderItemRules luciole::FolderMeasures::currentRules() const {
  return {.hidden = m_model.filter().showHidden, .backups = m_model.filter().showBackups};
}

void luciole::FolderMeasures::pumpItems() {
  while (!m_itemsJob.running && !m_itemsQueue.empty()) {
    const auto id = m_itemsQueue.back();
    m_itemsQueue.pop_back();
    const auto* entry = m_model.entry(id);
    if (!entry || !measurable(*entry)) {
      continue;
    }
    m_itemsJob.id = id;
    m_itemsJob.running = true;
    m_itemsJob.token = CancelToken{};
    runJob<FolderItemCount>(
        m_itemsJob.token,
        [folder = *entry, rules = m_itemRules, token = m_itemsJob.token, check = m_networkCheck] {
          const auto path = folder.location().nativePath();
          if (check && path && check(*path)) {
            // Network folders stay blank, as their sizes do.
            throwFileError(FileErrorKind::Unsupported, i18n::tr("properties.count.network-folder"));
          }
          return countFolderItems(folder, rules, token);
        },
        [this, lifetime = std::weak_ptr(m_lifetime), serial = m_itemsJob.serial](auto result) {
          if (!lifetime.expired()) {
            itemsCounted(serial, std::move(result));
          }
        }
    );
  }
}

void luciole::FolderMeasures::itemsCounted(std::uint64_t serial, JobResult<FolderItemCount> result) {
  if (serial != m_itemsJob.serial) {
    return;
  }
  const auto id = std::exchange(m_itemsJob.id, 0);
  m_itemsJob.running = false;
  const auto* entry = m_model.entry(id);
  if (entry && (result || result.error().kind != FileErrorKind::Cancelled)) {
    m_items.insert_or_assign(id, Items{result ? std::optional(*result) : std::nullopt, entry->etag()});
    if (result) {
      scheduleSort();
    }
  }
  pumpItems();
  notify();
}

bool luciole::FolderMeasures::syncItems() {
  bool resort = false;
  for (auto iterator = m_items.begin(); iterator != m_items.end();) {
    const auto* entry = m_model.entry(iterator->first);
    const auto& cached = iterator->second;
    if (!entry || (cached.etag && (!entry->etag() || *entry->etag() != *cached.etag))) {
      resort |= entry && cached.count && m_model.visible(iterator->first);
      iterator = m_items.erase(iterator);
    } else {
      ++iterator;
    }
  }
  if (m_itemsJob.running && m_model.entry(m_itemsJob.id) == nullptr) {
    cancelItems();
  }
  std::erase_if(m_itemsQueue, [this](EntryId id) { return !m_model.visible(id); });
  return resort;
}

void luciole::FolderMeasures::cancelItems() {
  m_itemsQueue.clear();
  cancelItemsJob();
}

void luciole::FolderMeasures::cancelItemsJob() {
  if (m_itemsJob.running) {
    // The serial drops the cancelled count's late reply.
    ++m_itemsJob.serial;
    m_itemsJob.token.cancel();
    m_itemsJob.running = false;
    m_itemsJob.id = 0;
  }
}

void luciole::FolderMeasures::requestSortItems() {
  if (m_model.sort().field != SortField::Items) {
    return;
  }
  std::unordered_set<EntryId> claimed(m_itemsQueue.begin(), m_itemsQueue.end());
  if (m_itemsJob.running) {
    claimed.insert(m_itemsJob.id);
  }
  std::vector<EntryId> wanted;
  for (const auto id : m_model.rows()) {
    if (m_items.contains(id) || claimed.contains(id)) {
      continue;
    }
    const auto* entry = m_model.knownEntry(id);
    if (entry && measurable(*entry)) {
      wanted.push_back(id);
    }
  }
  // Queued under the bound rows: the queue runs newest first.
  m_itemsQueue.insert(m_itemsQueue.begin(), wanted.begin(), wanted.end());
  pumpItems();
}

void luciole::FolderMeasures::cancelSort() {
  if (auto* source = std::exchange(m_sortTimeout, nullptr)) {
    g_source_destroy(source);
    g_source_unref(source);
  }
}

void luciole::FolderMeasures::scheduleSort() {
  // Not restarted by later totals: a long run of walks still re-sorts every 250 ms.
  if (m_sortTimeout || (!sortsBySize() && m_model.sort().field != SortField::Items)) {
    return;
  }
  m_sortTimeout = g_timeout_source_new(250);
  g_source_set_callback(
      m_sortTimeout,
      [](gpointer data) -> gboolean {
        auto* owner = static_cast<FolderMeasures*>(data);
        auto* source = std::exchange(owner->m_sortTimeout, nullptr);
        g_source_unref(source);
        owner->m_resort();
        // notify may reach an observer that destroys the controller.
        owner->notify();
        return G_SOURCE_REMOVE;
      },
      this, nullptr
  );
  g_source_attach(m_sortTimeout, g_main_context_default());
}

void luciole::FolderMeasures::pumpSizes() {
  for (auto& slot : m_sizeSlots) {
    while (!slot.running && !m_sizeQueue.empty()) {
      const auto id = m_sizeQueue.back();
      m_sizeQueue.pop_back();
      const auto* entry = m_model.entry(id);
      if (!entry || !measurable(*entry)) {
        continue;
      }
      const std::array<DirectoryEntry, 1> root{*entry};
      slot.id = id;
      slot.running = true;
      slot.started = std::chrono::steady_clock::now();
      (void)slot.service.start(root);
    }
  }
}

void luciole::FolderMeasures::sizeSlotChanged(std::size_t index) {
  auto& slot = m_sizeSlots[index];
  if (!slot.running) {
    return;
  }
  const auto& totals = slot.service.snapshot();
  if (totals.phase == FolderTotalsPhase::Running) {
    return;
  }
  slot.running = false;
  const bool cacheable = totals.phase == FolderTotalsPhase::Complete || totals.phase == FolderTotalsPhase::Unsupported;
  if (cacheable && slot.id != 0) {
    if (const auto* entry = m_model.entry(slot.id)) {
      const auto duration = std::chrono::steady_clock::now() - slot.started;
      m_sizes.insert_or_assign(
          slot.id, Size{totals, entry->etag(), std::chrono::duration_cast<std::chrono::milliseconds>(duration)}
      );
      if (totals.phase == FolderTotalsPhase::Complete) {
        scheduleSort();
      }
    }
  }
  slot.id = 0;
  pumpSizes();
  notify();
}

void luciole::FolderMeasures::release(const Location& root) {
  std::erase_if(m_watches, [this, &root](const auto& item) {
    const auto* entry = m_model.entry(item.first);
    return entry && locationWithin(entry->location().uri(), root);
  });
  std::erase_if(m_sizes, [this, &root](const auto& item) {
    const auto* entry = m_model.entry(item.first);
    return entry && locationWithin(entry->location().uri(), root);
  });
  for (auto& slot : m_sizeSlots) {
    if (!slot.running || slot.id == 0) {
      continue;
    }
    const auto* entry = m_model.entry(slot.id);
    if (entry && locationWithin(entry->location().uri(), root)) {
      slot.id = 0;
      slot.service.cancel();
    }
  }
  std::erase_if(m_items, [this, &root](const auto& item) {
    const auto* entry = m_model.entry(item.first);
    return entry && locationWithin(entry->location().uri(), root);
  });
  if (const auto* entry = m_itemsJob.running ? m_model.entry(m_itemsJob.id) : nullptr;
      entry && locationWithin(entry->location().uri(), root)) {
    // Only the running count holds the drive; queued folders are skipped once the listing drops them.
    cancelItems();
    pumpItems();
  }
}

void luciole::FolderMeasures::notify() const {
  // The callback may destroy this object, and with it m_changed.
  const auto callback = m_changed;
  callback();
}
