#include "fs/session/entry_ids.h"

void luciole::EntryIds::assign(BrowseCatalogue& catalogue, bool matchByIdentity) {
  for (std::size_t i = 0; i < catalogue.items.size(); ++i) {
    const auto brief = catalogue.brief(i);
    const auto previous = matchByIdentity
        ? m_names.findMatchingCatalogue(brief.name, catalogue.items[i].inodeHint, brief.type, brief.symlink)
        : m_names.find(brief.name);
    catalogue.items[i].id = previous ? *previous : m_next++;
  }
}

void luciole::EntryIds::assign(std::vector<DirectoryEntry>& entries, bool matchByIdentity) {
  for (auto& entry : entries) {
    if (m_resolve) {
      entry.id = m_resolve(entry);
    } else if (const auto previous = matchByIdentity ? m_names.findMatching(entry) : m_names.find(entry.name)) {
      entry.id = *previous;
    } else {
      entry.id = m_next++;
    }
  }
}

void luciole::EntryIds::assignBatch(std::vector<DirectoryEntry>& entries, bool matchByIdentity) {
  for (auto& entry : entries) {
    if (m_resolve) {
      entry.id = m_resolve(entry);
      continue;
    }
    const auto [scanned, inserted] = m_scanned.try_emplace(entry.name, 0);
    if (inserted) {
      const auto previous = matchByIdentity ? m_names.findMatching(entry) : m_names.find(entry.name);
      scanned->second = previous ? *previous : m_next++;
    }
    entry.id = scanned->second;
  }
}

template <typename Rows, typename NameOf> void luciole::EntryIds::reconcileRows(Rows& rows, NameOf nameOf) {
  if (m_resolve) {
    return;
  }
  std::unordered_set<std::uint64_t> used;
  used.reserve(rows.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    auto& id = rows[i].id;
    const std::string_view name = nameOf(i);
    if (const auto live = m_names.find(name)) {
      id = *live;
    }
    if (!used.insert(id).second) {
      id = m_next++;
      used.insert(id);
    }
    m_scanned.insert_or_assign(std::string(name), id);
  }
  m_names.forEach([&](std::string_view name, std::uint64_t id) {
    if (!used.contains(id)) {
      m_scanned.try_emplace(std::string(name), id);
    }
  });
}

void luciole::EntryIds::reconcile(BrowseCatalogue& catalogue) {
  reconcileRows(catalogue.items, [&](std::size_t i) { return catalogue.brief(i).name; });
}

void luciole::EntryIds::reconcile(std::vector<DirectoryEntry>& entries) {
  reconcileRows(entries, [&](std::size_t i) { return std::string_view(entries[i].name); });
}

bool luciole::EntryIds::assignPatched(
    DirectoryEntry& entry, const DirectoryEntry& previous, bool matchByIdentity
) const {
  if (m_resolve) {
    entry.id = m_resolve(entry);
    return true;
  }
  if (matchByIdentity && m_names.findMatching(entry) != previous.id) {
    return false;
  }
  entry.id = previous.id;
  return true;
}

void luciole::EntryIds::renamed(const char* from, const char* to) {
  std::optional<std::uint64_t> id;
  if (from != nullptr) {
    id = m_names.find(from);
    if (id) {
      m_unannounced.erase(*id);
    }
    m_names.set(from, std::nullopt);
  }
  if (to != nullptr) {
    if (const auto previous = m_names.find(to)) {
      m_unannounced.erase(*previous);
    }
    m_names.set(to, id);
  }
}

// A first addition can acknowledge an entry a refresh already discovered; replacements and delete/create sequences
// still get a new ID at the same name.
void luciole::EntryIds::replaced(std::string_view name, bool added) {
  const auto id = m_names.find(name);
  const bool announced = id && m_unannounced.erase(*id) != 0;
  if (!announced || !added) {
    m_names.set(name, std::nullopt);
  }
}

void luciole::EntryIds::publish(const DirectoryEntries& entries, bool awaitAdditions) {
  if (!m_unannounced.empty() || awaitAdditions) {
    const auto pending = std::exchange(m_unannounced, {});
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const auto entry = entries.brief(i);
      if (pending.contains(entry.id) || (awaitAdditions && !m_names.find(entry.name) && !m_names.changed(entry.name))) {
        m_unannounced.insert(entry.id);
      }
    }
  }
  m_names.index(entries);
  // The published entries carry the scan's names and IDs; only other names stay in the change table.
  for (const auto& [name, id] : m_scanned) {
    if (m_names.find(name) != id) {
      m_names.set(name, id);
    }
  }
  m_scanned = {};
}
