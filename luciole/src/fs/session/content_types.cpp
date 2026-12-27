#include "fs/session/content_types.h"

#include "fs/background_job.h"
#include "fs/native_listing.h"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace {
  // Each batch waits twice as long as the previous one, up to the maximum, so a large folder republishes only a few
  // times.
  constexpr std::chrono::milliseconds kMaxPublishInterval{1600};

  std::vector<std::optional<std::string>> sniffTypes(
      const std::string& folder, const std::vector<std::string>& names, std::size_t begin,
      std::chrono::milliseconds interval, const luciole::CancelToken& cancel
  ) {
    const auto deadline = std::chrono::steady_clock::now() + interval;
    const std::string_view separator = folder.ends_with('/') ? "" : "/";
    std::vector<std::optional<std::string>> types;
    for (auto i = begin; i < names.size() && !cancel.cancelled(); ++i) {
      types.push_back(luciole::sniffContentType(std::string(folder).append(separator).append(names[i])));
      if (std::chrono::steady_clock::now() >= deadline) {
        break;
      }
    }
    return types;
  }
} // namespace

void luciole::ContentTypes::begin(std::string folder) {
  stop();
  m_scan = std::make_shared<Scan>();
  m_scan->folder = std::move(folder);
}

void luciole::ContentTypes::stop() {
  if (m_scan) {
    m_scan->cancel.cancel();
    m_scan.reset();
  }
}

void luciole::ContentTypes::collect(NativeListing& listing) {
  if (listing.uncertain.empty()) {
    return;
  }
  const auto& shown = m_host.listing().entries;
  std::unordered_map<std::string_view, const DirectoryEntry*> previous;
  previous.reserve(shown.isCatalogue() ? std::min<std::size_t>(shown.size(), 1024) : shown.size());
  for (std::size_t i = 0; i < shown.size(); ++i) {
    if (const auto* entry = shown.known(i)) {
      previous.emplace(entry->name, entry);
    }
  }
  auto names = std::make_shared<Names>();
  for (const auto index : listing.uncertain) {
    auto& entry = listing.entries[index];
    const auto found = previous.find(entry.name);
    if (found != previous.end()
        && !m_guessed.contains(entry.name)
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
  m_scan->names = std::move(names);
}

bool luciole::ContentTypes::published() {
  m_guessed = {m_scan->names->begin(), m_scan->names->end()};
  return !m_guessed.empty();
}

void luciole::ContentTypes::sniff() {
  if (m_scan->names->empty()) {
    return;
  }
  const auto interval = m_scan->interval;
  m_scan->interval = std::min(2 * interval, kMaxPublishInterval);
  using Types = std::vector<std::optional<std::string>>;
  runJob<Types>(
      m_scan->cancel,
      [folder = m_scan->folder, names = m_scan->names, begin = m_scan->sniffed, interval, cancel = m_scan->cancel] {
        return sniffTypes(folder, *names, begin, interval, cancel);
      },
      [weak = weak_from_this(), scan = m_scan](JobResult<Types> types) {
        if (const auto self = weak.lock(); self && self->m_scan == scan) {
          // No types end the pass: after a failure the remaining files keep their guess.
          self->sniffed(types.value_or(Types{}));
        }
      }
  );
}

void luciole::ContentTypes::sniffed(const std::vector<std::optional<std::string>>& types) {
  const auto scan = m_scan;
  const auto& shown = m_host.listing().entries;
  std::vector<std::pair<std::size_t, const std::string*>> updates;
  for (std::size_t i = 0; i < types.size(); ++i) {
    const auto& name = (*scan->names)[scan->sniffed + i];
    m_guessed.erase(name);
    if (!types[i]) {
      continue;
    }
    if (const auto row = m_host.findRow(name)) {
      const auto* existing = shown.known(*row);
      if (existing && (!existing->contentType || *existing->contentType != *types[i])) {
        updates.emplace_back(*row, &*types[i]);
      }
    }
  }
  scan->sniffed += types.size();
  const bool done = types.empty() || scan->sniffed >= scan->names->size();
  if (!updates.empty()) {
    std::vector<DirectoryEntry> entries(shown.begin(), shown.end());
    for (const auto& [row, type] : updates) {
      auto& entry = entries[row];
      entry.contentType = InternedText(*type);
      // The guessed type decided whether to probe.
      entry.media = nullptr;
      entry.queriedDetails = static_cast<std::uint8_t>(entry.queriedDetails & ~EntryDetails::Media);
      entry.icon = m_host.typeIcon(entry);
    }
    m_host.publishContentTypes(std::move(entries), !done);
  } else if (done) {
    m_host.publishContentTypes(shown, false);
  }
  if (!done && m_scan == scan) {
    sniff();
  }
}
