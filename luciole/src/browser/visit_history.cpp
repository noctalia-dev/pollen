#include "browser/visit_history.h"

#include "fs/file_query.h"

#include <algorithm>
#include <expected>
#include <ranges>
#include <string_view>
#include <utility>

namespace {
  constexpr std::size_t kMaxVisits = 128;
  constexpr std::size_t kBulkMetadataRows = 512;

  std::optional<luciole::Visit::Reference>
  reference(const luciole::DirectoryModel& model, std::optional<luciole::EntryId> id) {
    const auto* entry = id ? model.entry(*id) : nullptr;
    auto identity = entry ? entry->identity() : std::nullopt;
    if (!identity) {
      return std::nullopt;
    }
    return luciole::Visit::Reference{entry->location().uri(), std::move(*identity)};
  }
} // namespace

std::vector<luciole::EntryId> luciole::VisitHistory::UnidentifiedRows::ids() const {
  auto result = selected;
  for (const auto id : {focus, anchor, first}) {
    if (id) {
      result.push_back(*id);
    }
  }
  return result;
}

std::vector<luciole::Location> luciole::VisitHistory::locations() const {
  return m_visits
      | std::views::take(m_index + 1)
      | std::views::transform(&Visit::location)
      | std::ranges::to<std::vector>();
}

void luciole::VisitHistory::add(const Location& location, const BrowseViewport& viewport) {
  if (!m_visits.empty()) {
    m_visits.erase(m_visits.begin() + static_cast<std::ptrdiff_t>(m_index + 1), m_visits.end());
  }
  m_visits.push_back({location, {}, viewport, {}, {}, {}, {}});
  if (m_visits.size() > kMaxVisits) {
    m_visits.erase(m_visits.begin());
  }
  m_index = m_visits.size() - 1;
}

void luciole::VisitHistory::copyVisits(const VisitHistory& source) {
  m_visits = source.m_visits;
  m_index = source.m_index;
}

void luciole::VisitHistory::save(
    const DirectoryModel& model, const std::string& query, const std::function<BrowseViewport()>& viewport
) {
  if (m_visits.empty() || m_restoring) {
    return;
  }
  auto& visit = current();
  visit.query = query;
  if (viewport) {
    visit.viewport = viewport();
  }
  visit.selected.clear();
  visit.selected.reserve(model.selection().selected.size());
  for (const auto id : model.selectedIds()) {
    if (auto item = reference(model, id)) {
      visit.selected.push_back(std::move(*item));
    }
  }
  visit.focus = reference(model, model.selection().focused);
  visit.anchor = reference(model, model.selection().anchor);
  visit.first = reference(model, visit.viewport.first);
  visit.viewport.first.reset();
}

void luciole::VisitHistory::beginRestore() {
  m_restoredViewport.reset();
  m_restoring = true;
  ++m_serial;
}

void luciole::VisitHistory::cancelRestore() {
  m_restoring = false;
  m_restoredViewport.reset();
}

bool luciole::VisitHistory::restore(DirectoryModel& model) {
  const auto status = model.snapshot().status;
  if (!m_restoring || m_identifying || (status != DirectoryStatus::Ready && status != DirectoryStatus::Error)) {
    return true;
  }
  const auto& visit = current();
  // Only the visit's own references need resolving; a first visit has none.
  std::unordered_map<std::string_view, std::optional<EntryId>> visible;
  const auto want = [&](const std::optional<Visit::Reference>& reference) {
    if (reference) {
      visible.try_emplace(reference->uri);
    }
  };
  for (const auto& item : visit.selected) {
    visible.try_emplace(item.uri);
  }
  want(visit.focus);
  want(visit.anchor);
  want(visit.first);
  std::size_t unresolved = visible.size();
  const auto& entries = model.snapshot().entries;
  for (std::size_t source = 0; source < entries.size() && unresolved != 0; ++source) {
    const auto id = entries.brief(source).id;
    const auto found = visible.find(entries.location(source).uri());
    if (found != visible.end() && !found->second && std::ranges::contains(model.rows(), id)) {
      found->second = id;
      --unresolved;
    }
  }
  std::vector<EntryId> needed;
  for (const auto& [uri, id] : visible) {
    if (id) {
      needed.push_back(*id);
    }
  }
  if (model.metadataPending(needed)) {
    m_bulkMetadata = needed.size() > kBulkMetadataRows;
    return false;
  }
  const auto resolve = [&](const Visit::Reference& reference) -> std::optional<EntryId> {
    const auto found = visible.find(reference.uri);
    if (found == visible.end() || !found->second || model.entry(*found->second)->identity() != reference.identity) {
      return std::nullopt;
    }
    return found->second;
  };
  SelectionState selection;
  selection.selected.reserve(visit.selected.size());
  for (const auto& item : visit.selected) {
    if (const auto id = resolve(item)) {
      selection.selected.insert(*id);
    }
  }
  selection.focused = visit.focus.and_then(resolve);
  selection.anchor = visit.anchor.and_then(resolve);
  auto viewport = visit.viewport;
  viewport.first = visit.first.and_then(resolve);
  model.restoreInteraction(std::move(selection), viewport.first);
  m_restoredViewport = viewport;
  m_restoring = false;
  m_bulkMetadata = false;
  return true;
}

std::optional<luciole::BrowseViewport> luciole::VisitHistory::takeRestoredViewport() {
  return std::exchange(m_restoredViewport, std::nullopt);
}

void luciole::VisitHistory::setViewMode(ViewMode mode) {
  if (!m_visits.empty()) {
    current().viewport.mode = mode;
  }
  if (m_restoredViewport) {
    m_restoredViewport->mode = mode;
  }
}

std::optional<luciole::VisitHistory::UnidentifiedRows>
luciole::VisitHistory::unidentifiedRows(const DirectoryModel& model, std::optional<EntryId> firstVisible) {
  UnidentifiedRows rows{
      .entries = model.snapshot().entries,
      .selected = model.selectedIds(),
      .focus = model.selection().focused,
      .anchor = model.selection().anchor,
      .first = firstVisible,
      .uris = {}
  };
  const auto wanted = rows.ids();
  if (!model.metadataPending(wanted)) {
    return std::nullopt;
  }
  for (const auto id : wanted) {
    if (const auto location = model.location(id)) {
      rows.uris.emplace(id, location->uri());
    }
  }
  return rows;
}

void luciole::VisitHistory::identify(UnidentifiedRows rows, std::function<void()> identified) {
  auto wanted = rows.ids();
  m_identifying = true;
  m_identityToken = CancelToken{};
  auto entries = std::exchange(rows.entries, {});
  queryEntryIdentities(
      std::move(entries), std::move(wanted), m_identityToken,
      [this, token = m_identityToken, rows = std::move(rows),
       identified = std::move(identified)](std::expected<EntryIdentities, FileError> identities) {
        // Destroying the history cancels the token too.
        if (token.cancelled()) {
          return;
        }
        const auto identifiedReference = [&](EntryId id) -> std::optional<Visit::Reference> {
          if (!identities) {
            return std::nullopt;
          }
          const auto found = identities->find(id);
          const auto uri = rows.uris.find(id);
          if (found == identities->end() || uri == rows.uris.end()) {
            return std::nullopt;
          }
          return Visit::Reference{uri->second, found->second};
        };
        auto& visit = current();
        visit.selected.clear();
        for (const auto id : rows.selected) {
          if (auto item = identifiedReference(id)) {
            visit.selected.push_back(std::move(*item));
          }
        }
        visit.focus = rows.focus.and_then(identifiedReference);
        visit.anchor = rows.anchor.and_then(identifiedReference);
        visit.first = rows.first.and_then(identifiedReference);
        m_identifying = false;
        m_restoring = true;
        identified();
      }
  );
}

void luciole::VisitHistory::cancelRequests() {
  m_identityToken.cancel();
  m_identifying = false;
  m_bulkMetadata = false;
}
