#include "operations/history/owned_outputs.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/history/history_revisions.h"

#include <algorithm>
#include <fcntl.h>
#include <ranges>
#include <utility>

namespace {
  using namespace luciole;
  auto covers(const Location& location) {
    return [&location](const OwnedOutputs::Item& item) { return atOrBelow(location, item.location); };
  }
} // namespace

bool luciole::atOrBelow(const Location& location, const Location& parent) {
  return transferLocationsEqual(location, parent) || transferLocationInside(location, parent);
}

const luciole::OwnedOutputs::Item* luciole::OwnedOutputs::owner(const Location& location) const {
  const auto found = std::ranges::find_if(m_items, covers(location));
  return found == m_items.end() ? nullptr : &*found;
}

void luciole::OwnedOutputs::checkOwner(const Location& location, std::size_t& remaining) {
  if (auto found = std::ranges::find_if(m_items, covers(location)); found != m_items.end()) {
    found->proof.verify(found->location, m_token, *m_revisions);
    if (!found->proof.recursive && !transferLocationsEqual(found->location, location)) {
      const auto parent =
          checkedFd(::open(found->location.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
      found->proof = OutputProof::capture(parent.get(), *found->location.basename(), remaining, m_token);
      found->proof.remember(*m_revisions);
    }
  }
}

luciole::OutputProof* luciole::OwnedOutputs::proofAt(const Location& location) {
  const auto found = std::ranges::find_if(m_items, covers(location));
  if (found == m_items.end()) {
    return nullptr;
  }
  auto* result = &found->proof;
  std::vector<std::string> names;
  auto current = location;
  while (!transferLocationsEqual(current, found->location)) {
    names.push_back(*current.basename());
    current = *current.parent();
  }
  for (const auto& name : std::views::reverse(names)) {
    const auto child = std::ranges::find(result->children, name, &OutputProof::name);
    if (child == result->children.end()) {
      return nullptr;
    }
    result = &*child;
  }
  return result;
}

void luciole::OwnedOutputs::edit(const Location& location, std::optional<OutputProof> value) {
  const auto found = std::ranges::find_if(m_items, covers(location));
  if (found == m_items.end()) {
    if (value) {
      std::erase_if(m_items, [&](const auto& item) { return atOrBelow(item.location, location); });
      m_items.push_back({location, std::move(*value)});
    }
    return;
  }
  if (transferLocationsEqual(found->location, location)) {
    if (value) {
      found->proof = std::move(*value);
    } else {
      m_items.erase(found);
    }
    return;
  }
  std::vector<std::string> names;
  auto current = location;
  while (!transferLocationsEqual(current, found->location)) {
    names.push_back(*current.basename());
    current = *current.parent();
  }
  auto* proof = &found->proof;
  std::vector<std::pair<OutputProof*, Location>> ancestors{{proof, current}};
  for (const auto& name : std::views::reverse(names)) {
    auto child = std::ranges::find(proof->children, name, &OutputProof::name);
    if (current.child(name) == location) {
      if (child != proof->children.end()) {
        proof->children.erase(child);
      }
      if (value) {
        value->name = name;
        proof->children.push_back(std::move(*value));
        std::ranges::sort(proof->children, {}, &OutputProof::name);
      }
      break;
    }
    if (child == proof->children.end() || !child->directory()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.unknown-folder"));
    }
    current = current.child(name);
    proof = &*child;
    ancestors.emplace_back(proof, current);
  }
  for (auto& [ancestor, path] : ancestors) {
    ancestor->refreshFolder(path, m_token);
    m_editedFolders.insert(path.uri());
  }
}

void luciole::OwnedOutputs::refreshEdited() {
  for (const auto& name : m_editedFolders) {
    const auto path = Location::fromUri(name);
    if (!owner(path)) {
      continue;
    }
    auto* proof = proofAt(path);
    if (!proof) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.folder-disappeared"));
    }
    proof->refreshFolder(path, m_token);
  }
  m_editedFolders.clear();
}

void luciole::OwnedOutputs::verify(const CancelToken& token) const {
  for (const auto& item : m_items) {
    item.proof.verify(item.location, token, *m_revisions);
  }
}
