#pragma once

#include "fs/directory_session.h"
#include "fs/session/name_ids.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace luciole {
  // Gives a session's entries their IDs, and keeps them for the same files across rescans and renames. With a
  // consumer's resolver, the IDs come from there. `matchByIdentity` is for folders without a live monitor: only the
  // same file keeps its ID, not whatever has its name now. Main thread only.
  class EntryIds {
  public:
    explicit EntryIds(DirectorySession::IdResolver resolve) : m_resolve(std::move(resolve)) {}

    bool resolved() const { return static_cast<bool>(m_resolve); }
    void clear() { m_names.clear(); }
    void forget(std::string_view name) { m_names.set(name, std::nullopt); }
    // The row of a name in the published entries.
    std::optional<std::size_t> findRow(std::string_view name) const { return m_names.findIndex(name); }

    // A listing that names each child once.
    void assign(BrowseCatalogue& catalogue, bool matchByIdentity);
    void assign(std::vector<DirectoryEntry>& entries, bool matchByIdentity);
    // A listing read in batches, which may repeat a name; beginScan() starts it.
    void beginScan() { m_scanned = {}; }
    void assignBatch(std::vector<DirectoryEntry>& entries, bool matchByIdentity);
    // Prefers the IDs that monitor events maintained during a scan, keeps the scan's IDs unique, and keeps the live
    // IDs of names the scan missed for the follow-up rescan.
    void reconcile(BrowseCatalogue& catalogue);
    void reconcile(std::vector<DirectoryEntry>& entries);
    // Gives a row that was read again its ID. False when it is another file than `previous`.
    bool assignPatched(DirectoryEntry& entry, const DirectoryEntry& previous, bool matchByIdentity) const;

    // A monitor event moved the child `from` to the name `to`; null for a name outside the folder.
    void renamed(const char* from, const char* to);
    // The child was created or moved in when `added`, otherwise deleted or moved out.
    void replaced(std::string_view name, bool added);

    // `entries` are the finished scan's. With `awaitAdditions`, the monitor may still announce its new names.
    void publish(const DirectoryEntries& entries, bool awaitAdditions);
    // The published entries changed without a scan.
    void index(const DirectoryEntries& entries) { m_names.index(entries); }
    // The same rows with other facts.
    void rebase(const DirectoryEntries& entries) { m_names.rebase(entries); }
    void forgetUnannounced() { m_unannounced.clear(); }

  private:
    template <typename Rows, typename NameOf> void reconcileRows(Rows& rows, NameOf nameOf);

    DirectorySession::IdResolver m_resolve;
    NameIds m_names;
    std::uint64_t m_next = 1;
    // IDs of the running scan's entries by name.
    std::unordered_map<std::string, std::uint64_t> m_scanned;
    // A refresh can discover a new entry before its first addition notification arrives.
    std::unordered_set<std::uint64_t> m_unannounced;
  };
} // namespace luciole
