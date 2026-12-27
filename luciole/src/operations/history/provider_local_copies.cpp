#include "operations/history/provider_local_copies.h"

#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/transfer/provider_transfer.h"

#include <atomic>

namespace {
  using namespace luciole;
  namespace ph = luciole::provider_history;
  Location copyItem(const Location& source, const Location& parent, const CancelToken& token) {
    ProviderTransfer transfer({{source}, parent, TransferAction::Copy});
    std::atomic<std::uint64_t> bytes{0};
    std::atomic<std::size_t> completed{0};
    const auto results =
        transfer.run(token, bytes, completed, [](const TransferConflict&) { return TransferConflictChoice::Cancel; });
    if (results.size() != 1 || results.front().outcome != TransferOutcome::Copied || !results.front().destination) {
      if (!results.empty() && results.front().error) {
        throw FileErrorException(*results.front().error);
      }
      throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.publish-failed"));
    }
    return *results.front().destination;
  }
} // namespace

luciole::Location luciole::ProviderLocalCopies::payload(bool predecessor) const {
  return m_folder.child(predecessor ? "previous" : "item").child(m_name);
}

std::vector<std::string> luciole::ProviderLocalCopies::containers() const {
  std::vector<std::string> names;
  if (m_item.created) {
    names.emplace_back("item");
  }
  if (m_previous.created) {
    names.emplace_back("previous");
  }
  return names;
}

void luciole::ProviderLocalCopies::store(
    const Location& source, const ph::Tree& proof, bool predecessor, const CancelToken& token
) {
  auto& copy = predecessor ? m_previous : m_item;
  const auto container = m_folder.child(predecessor ? "previous" : "item");
  ph::createDirectory(container, token);
  copy.created = true;
  copy.container = ph::directoryProof(container, token);
  const auto copied = copyItem(source, container, token), target = payload(predecessor);
  if (copied != target) {
    ph::move(copied, target, token);
  }
  ph::Budget budget;
  auto retained = ph::capture(target, budget, token);
  if (!ph::sameContents(proof, retained)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.retained-differs"));
  }
  ph::verify(source, proof, token);
  copy.tree = std::move(retained);
}

void luciole::ProviderLocalCopies::validateStored(bool predecessor, const CancelToken& token) const {
  const auto& [created, container, tree] = stored(predecessor);
  if (!container || ph::directoryProof(container->location, token).attributes != container->attributes) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.local-parent-changed"));
  }
  const auto names = ph::children(container->location, token, 1);
  if (!tree) {
    if (!names.empty()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.local-unverified-kept"));
    }
    return;
  }
  if (names != std::vector<std::string>{m_name}) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.local-unknown-entries"));
  }
  ph::verify(payload(predecessor), *tree, token);
}

void luciole::ProviderLocalCopies::validate(bool replacing, const CancelToken& token) const {
  if (!m_item.tree || (replacing && !m_previous.tree)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.local-incomplete"));
  }
  validateStored(false, token);
  if (replacing) {
    validateStored(true, token);
  }
}

bool luciole::ProviderLocalCopies::matches(bool predecessor, const ph::Tree& tree) const {
  return ph::sameContents(tree, *stored(predecessor).tree);
}

luciole::Location
luciole::ProviderLocalCopies::copyTo(bool predecessor, const Location& parent, const CancelToken& token) const {
  return copyItem(payload(predecessor), parent, token);
}

void luciole::ProviderLocalCopies::remove(const CancelToken& token) const {
  // Check both versions before discarding either one.
  for (bool predecessor : {false, true}) {
    if (stored(predecessor).created) {
      validateStored(predecessor, token);
    }
  }
  for (bool predecessor : {false, true}) {
    const auto& copy = stored(predecessor);
    if (!copy.created) {
      continue;
    }
    if (copy.tree) {
      ph::remove(payload(predecessor), *copy.tree, token);
    }
    ph::erase(m_folder.child(predecessor ? "previous" : "item"), token);
  }
}
