#pragma once

#include "browser/directory_model.h"
#include "fs/background_job.h"
#include "fs/cancel_token.h"
#include "fs/folder_item_count.h"
#include "fs/folder_totals.h"
#include "model/directory_options.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <glib.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace luciole {
  // What the listed folders hold: their total sizes for the Size column and their item counts for the Items column.
  // Bound rows ask for theirs; sorting by either column asks for every listed folder, and the model then orders
  // folders by these totals and re-sorts as they arrive. A bound row goes ahead of folders queued only for the sort.
  class FolderMeasures {
  public:
    // `resort` re-sorts the model by the current totals; like a publication, it keeps a pending viewport restore.
    // `changed` and `folderChanged` may destroy this object. `folderChanged` names a measured folder whose row should
    // be read again.
    FolderMeasures(
        DirectoryModel& model, FolderTotalsService::NetworkFilesystemCheck networkCheck, std::function<void()> resort,
        std::function<void()> changed, std::function<void(const Location&)> folderChanged
    );
    ~FolderMeasures();
    FolderMeasures(const FolderMeasures&) = delete;
    FolderMeasures& operator=(const FolderMeasures&) = delete;

    // Sizes are lazily walked, cached per entry and dropped when the folder changes. Nothing is walked while disabled.
    void requestSize(EntryId id);
    const FolderTotalsSnapshot* size(EntryId id) const;
    // Disabling drops queued walks and stops running ones; cached sizes stay but no longer order rows.
    void setSizesEnabled(bool enabled);
    bool sizesEnabled() const { return m_sizesEnabled; }
    // Drops cached sizes and running walks so visible rows count again under the new limit.
    void setSizeLimit(std::size_t items);
    std::size_t sizeLimit() const { return m_sizeLimit; }

    // What each folder directly holds under the listing's hidden and backup rules, read one folder at a time apart from
    // the size walks so both columns fill independently. Cached per entry; dropped when the folder or those rules
    // change.
    void requestItems(EntryId id);
    // Null until counted, and for a folder that could not be counted.
    const FolderItemCount* items(EntryId id) const;

    // Forgets every size and count, so that the rows in view ask again.
    void remeasure();

    // The model's sort, filter or rows changed outside a publication.
    void projectionChanged();
    // The model took a new listing.
    void listingPublished();
    void cancelSort();
    // Stops reading under root and forgets what was read there, so its drive can be removed.
    void release(const Location& root);

  private:
    // At most two concurrent walks for visible list rows; a finished walk only warms the cache.
    struct SizeSlot {
      FolderTotalsService service;
      EntryId id = 0;
      bool running = false;
      std::chrono::steady_clock::time_point started;
    };
    struct Size {
      FolderTotalsSnapshot totals;
      std::optional<std::string> etag;
      std::chrono::milliseconds duration{0};
    };
    // Reports changes directly inside one measured folder. The parent's listing does not see them.
    class Watch;
    // Null count: the folder could not be counted (refused, unreadable or replaced); kept so it is not retried.
    struct Items {
      std::optional<FolderItemCount> count;
      std::optional<std::string> etag;
    };

    // Watches a measured folder whose row was bound. `duration` is how long measuring it took.
    void watch(EntryId id, std::chrono::milliseconds duration = {});
    void watchedChanged(EntryId id);
    bool sortsBySize() const;
    void pumpSizes();
    void sizeSlotChanged(std::size_t index);
    // Drops the totals of folders that changed or left. True when a listed folder lost the total it was sorted by.
    bool syncSizes();
    void cancelSizes();
    // Queues every listed folder without a total, on each publication, a switch to Size or more rows.
    void requestSortSizes();
    FolderItemRules currentRules() const;
    void pumpItems();
    void itemsCounted(std::uint64_t serial, JobResult<FolderItemCount> result);
    // As syncSizes(), for item counts.
    bool syncItems();
    void cancelItems();
    // Stops the running count only; queued folders stay.
    void cancelItemsJob();
    void requestSortItems();
    // Arriving totals re-sort at most every 250 ms.
    void scheduleSort();
    void notify() const;

    DirectoryModel& m_model;
    FolderTotalsService::NetworkFilesystemCheck m_networkCheck;
    std::function<void()> m_resort;
    std::function<void()> m_changed;
    std::function<void(const Location&)> m_folderChanged;
    std::array<SizeSlot, 2> m_sizeSlots;
    std::vector<EntryId> m_sizeQueue;
    std::unordered_map<EntryId, Size> m_sizes;
    std::unordered_map<EntryId, std::unique_ptr<Watch>> m_watches;
    std::size_t m_sizeLimit = folderSizeItemLimit(kDefaultFolderSizeLimit);
    bool m_sizesEnabled = false;
    // One count at a time: a names-only read is quick, so the queue drains fast without a second worker.
    struct {
      EntryId id = 0;
      CancelToken token;
      std::uint64_t serial = 0;
      bool running = false;
    } m_itemsJob;
    std::vector<EntryId> m_itemsQueue;
    std::unordered_map<EntryId, Items> m_items;
    FolderItemRules m_itemRules; // What m_items was counted under.
    GSource* m_sortTimeout = nullptr;
    bool m_sortingBySize = false;
    bool m_sortingByItems = false;
    std::size_t m_sortRowCount = 0;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  };
} // namespace luciole
