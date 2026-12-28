#include "fs/session/catalogue_facts.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/session/entry_reader.h"

#include <gio/gio.h>

namespace {
  constexpr std::size_t kMaxRequests = 1024;
  constexpr std::size_t kMaxRecent = 1024;
  constexpr std::size_t kBatch = 128;

  bool answered(const luciole::DirectoryEntry& entry, std::uint8_t details) {
    return entry.metadataFailed || (entry.queriedDetails & details) == details;
  }
} // namespace

void luciole::CatalogueFacts::request(std::size_t index, std::uint64_t id, std::uint8_t details) {
  const auto& snapshot = m_listing.listing();
  if (snapshot.status != DirectoryStatus::Ready
      || !snapshot.entries.isCatalogue()
      || index >= snapshot.entries.size()
      || snapshot.entries.brief(index).id != id
      || m_requested.size() >= kMaxRequests) {
    return;
  }
  if (const auto* known = snapshot.entries.known(index); known && answered(*known, details)) {
    return;
  }
  if (const auto running = m_inFlight.find(index);
      running != m_inFlight.end() && (running->second & details) == details) {
    return;
  }
  m_requested[index] |= details;
  queue();
}

void luciole::CatalogueFacts::refresh(const std::vector<std::size_t>& indices) {
  const auto& entries = m_listing.listing().entries;
  for (const auto index : indices) {
    if (index >= entries.size()) {
      continue;
    }
    if (const auto* known = entries.known(index)) {
      m_forced.insert(index);
      m_requested[index] |= known->queriedDetails;
    }
  }
  if (!m_listing.rowsFrozen()) {
    queue();
  }
}

bool luciole::CatalogueFacts::refresh(const std::vector<std::string>& names, bool network) {
  std::vector<std::size_t> rows;
  for (const auto& name : names) {
    const auto row = m_listing.findRow(name);
    if (!row || (!network && m_listing.listing().entries.brief(*row).type == FileType::Directory)) {
      return false;
    }
    rows.push_back(*row);
  }
  refresh(rows);
  return true;
}

void luciole::CatalogueFacts::queue() {
  if (m_requested.empty() || m_idle != 0 || m_running || !m_host.factsSource()) {
    return;
  }
  m_idle = g_idle_add_full(
      G_PRIORITY_DEFAULT_IDLE,
      [](gpointer data) -> gboolean {
        if (const auto self = static_cast<std::weak_ptr<CatalogueFacts>*>(data)->lock()) {
          self->m_idle = 0;
          self->prepare();
        }
        return G_SOURCE_REMOVE;
      },
      new std::weak_ptr<CatalogueFacts>(weak_from_this()),
      [](gpointer data) { delete static_cast<std::weak_ptr<CatalogueFacts>*>(data); }
  );
}

void luciole::CatalogueFacts::resumeRefresh() {
  if (!m_forced.empty()) {
    prepare();
  }
}

void luciole::CatalogueFacts::stop(bool keepRequests) {
  if (m_idle != 0) {
    g_source_remove(std::exchange(m_idle, 0));
  }
  if (keepRequests) {
    requeue();
  } else {
    clear();
    m_inFlight.clear();
  }
  m_running = false;
  m_cancel.cancel();
  m_cancel = CancelToken();
}

void luciole::CatalogueFacts::clear() {
  m_requested.clear();
  m_forced.clear();
  m_recent.clear();
}

void luciole::CatalogueFacts::requeue() {
  for (const auto& [index, details] : m_inFlight) {
    m_requested[index] |= details;
    m_forced.insert(index);
  }
  m_inFlight.clear();
}

void luciole::CatalogueFacts::prepare() {
  const auto& entries = m_listing.listing().entries;
  if (m_running || m_requested.empty() || !entries.isCatalogue()) {
    return;
  }
  auto source = m_host.factsSource();
  if (!source) {
    return;
  }
  std::vector<std::pair<std::size_t, std::uint8_t>> rows;
  Rows forcedRows;
  for (auto it = m_requested.begin(); it != m_requested.end() && rows.size() < kBatch;) {
    if (m_listing.rowsFrozen() && m_forced.contains(it->first)) {
      ++it;
      continue;
    }
    auto [index, details] = *it;
    it = m_requested.erase(it);
    const bool forced = m_forced.erase(index) != 0;
    if (index >= entries.size()) {
      continue;
    }
    if (const auto* known = entries.known(index)) {
      if (!forced && answered(*known, details)) {
        continue;
      }
      details |= known->queriedDetails;
    }
    if (forced) {
      forcedRows[index] = details;
    }
    rows.emplace_back(index, details);
    m_inFlight[index] = details;
  }
  if (rows.empty()) {
    return;
  }
  m_running = true;
  runJob<Reply>(
      m_cancel,
      [entries, source = std::move(*source), rows = std::move(rows), cancel = m_cancel] {
        return read(entries, source, rows, cancel);
      },
      [weak = weak_from_this(), entries, forced = std::move(forcedRows), cancel = m_cancel](JobResult<Reply> reply) {
        const auto self = weak.lock();
        if (!self || cancel.cancelled()) {
          return;
        }
        self->m_running = false;
        if (reply) {
          self->finished(entries, forced, std::move(*reply));
        } else {
          self->m_inFlight.clear(); // The rows stay pending, and are requested again when next shown.
        }
      }
  );
}

luciole::CatalogueFacts::Reply luciole::CatalogueFacts::read(
    const DirectoryEntries& entries, const CatalogueFactsHost::Source& source,
    const std::vector<std::pair<std::size_t, std::uint8_t>>& rows, const CancelToken& cancel
) {
  Reply reply;
  FileIconPool icons;
  const auto path = source.folder->nativePath();
  icons.setLocalFolder(path ? path->c_str() : nullptr);
  std::vector<std::size_t> indices;
  indices.reserve(rows.size());
  reply.facts.reserve(rows.size());
  for (const auto& [index, details] : rows) {
    if (cancel.cancelled()) {
      return reply;
    }
    const auto brief = entries.brief(index);
    const auto file = gioFile(source.folder->child(std::string(brief.name)));
    const auto attributes = rowAttributes(details, source.network);
    const GioPtr<GFileInfo> info(g_file_query_info(
        file.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(cancel), nullptr
    ));
    DirectoryEntry entry;
    if (info) {
      entry = readEntry(info.get(), source.folder, icons, true);
    } else {
      entry.place = EntryPlace::inFolder(source.folder);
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
    reply.facts.emplace_back(index, std::move(entry));
    indices.push_back(index);
  }
  reply.validation = validateCatalogueRows(*entries.catalogue(), indices, gioCancellable(cancel));
  if (reply.validation.unavailable) {
    for (auto& [index, entry] : reply.facts) {
      entry.metadataFailed = true;
      entry.queriedDetails = EntryDetails::All;
    }
  }
  return reply;
}

void luciole::CatalogueFacts::finished(const DirectoryEntries& entries, const Rows& forced, Reply reply) {
  if (!m_host.factsSource()) {
    requeue();
    return;
  }
  m_inFlight.clear();
  const auto& listed = m_listing.listing().entries;
  if (!listed.sameCatalogue(entries)) {
    prepare();
    return;
  }
  if (reply.validation.parentChanged || !reply.validation.changed.empty()) {
    m_host.catalogueOutdated(reply.validation, !forced.empty());
    return;
  }
  if (m_listing.rowsFrozen() && !forced.empty()) {
    for (const auto& [index, details] : forced) {
      m_forced.insert(index);
      m_requested[index] |= details;
    }
    std::erase_if(reply.facts, [&](const auto& fact) { return forced.contains(fact.first); });
    if (reply.facts.empty()) {
      return;
    }
  }
  std::unordered_map<std::size_t, DirectoryEntry> fresh;
  for (auto& [index, entry] : reply.facts) {
    std::erase(m_recent, index);
    m_recent.push_back(index);
    m_host.completeRow(entry);
    fresh.emplace(index, std::move(entry));
  }
  while (m_recent.size() > kMaxRecent) {
    m_recent.pop_front();
  }
  std::vector<std::pair<std::size_t, DirectoryEntry>> retained;
  retained.reserve(m_recent.size());
  for (const auto index : m_recent) {
    if (const auto found = fresh.find(index); found != fresh.end()) {
      retained.emplace_back(index, std::move(found->second));
    } else if (const auto* entry = listed.known(index)) {
      retained.emplace_back(index, *entry);
    }
  }
  const auto cancel = m_cancel;
  m_host.publishFacts(listed.withFacts(std::move(retained)));
  if (!cancel.cancelled()) {
    prepare();
  }
}
