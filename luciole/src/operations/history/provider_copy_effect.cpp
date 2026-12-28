#include "operations/history/provider_copy_effect.h"

#include "fs/background_job.h"
#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/history/history_mount.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <print>
#include <string_view>
#include <utility>

namespace {
  using namespace luciole;
  namespace ph = luciole::provider_history;
  constexpr const char* kMarker = ProviderMarkerFolder::kMarker;
  std::atomic<unsigned> pendingCleanup{0};
  std::mutex cleanupMutex;
  std::vector<FileError> cleanupErrors;

  // Cleanup is best effort; request cancellation rather than holding shutdown indefinitely on a lost server.
  class CleanupDeadline {
  public:
    CleanupDeadline() : m_source(g_timeout_source_new_seconds(5)) {
      g_source_set_callback(
          m_source,
          [](gpointer data) -> gboolean {
            static_cast<CancelToken*>(data)->cancel();
            return G_SOURCE_REMOVE;
          },
          new CancelToken(token), [](gpointer data) { delete static_cast<CancelToken*>(data); }
      );
      g_source_attach(m_source, nullptr);
    }
    ~CleanupDeadline() {
      g_source_destroy(m_source);
      g_source_unref(m_source);
    }
    CleanupDeadline(const CleanupDeadline&) = delete;
    CleanupDeadline& operator=(const CleanupDeadline&) = delete;
    CancelToken token;

  private:
    GSource* m_source;
  };
  std::vector<ph::DirectoryProof>
  containingFolders(const Location& destination, const std::optional<Location>& root, const CancelToken& token) {
    std::vector<ph::DirectoryProof> result;
    for (auto current = destination.parent(); current && result.size() < 129; current = current->parent()) {
      result.push_back(ph::directoryProof(*current, token));
      if (!root || *current == *root) {
        std::ranges::reverse(result);
        return result;
      }
    }
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.unbounded-parent"));
  }
} // namespace

luciole::ProviderCopyEffect::ProviderCopyEffect(
    Location destination, const Location& storageParent, provider_history::Tree tree,
    std::optional<provider_history::Tree> previous, std::vector<provider_history::DirectoryProof> parents
)
    : m_destination(std::move(destination)), m_anchor(storageParent), m_tree(std::move(tree)),
      m_parents(std::move(parents)), m_previous(std::move(previous)) {}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepareWithStorage(
    const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
    bool replacement, const std::optional<Location>& historyRoot, bool local
) {
  auto parents = containingFolders(destination, historyRoot, token);
  auto tree = provider_history::capture(staged, budget, token);
  auto previous = replacement ? std::optional(provider_history::capture(destination, budget, token)) : std::nullopt;
  const auto parent = destination.parent();
  const auto name = destination.basename();
  if (!parent || !name) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.no-parent"));
  }
  auto effect = std::shared_ptr<ProviderCopyEffect>(
      new ProviderCopyEffect(
          destination, local ? Location::fromPath(g_get_tmp_dir()) : *parent, std::move(tree), std::move(previous),
          std::move(parents)
      ),
      [](ProviderCopyEffect* raw) {
        auto owned = std::unique_ptr<ProviderCopyEffect>(raw);
        ++pendingCleanup;
        detail::runInThread(
            [owned = std::move(owned)] {
              try {
                owned->cleanup();
              } catch (...) {
                auto error = currentFileError();
                error.message += " "
                    + (owned->m_peer ? i18n::tr(
                                           "transfer.remote-undo.inspect-history-binding", "path",
                                           owned->anchor().uri(), "binding", owned->m_peer->location().uri()
                                       )
                                     : i18n::tr("transfer.remote-undo.inspect-history", "path", owned->anchor().uri()));
                std::println(stderr, "[file-history] {}", error.message);
                const std::scoped_lock lock(cleanupMutex);
                if (cleanupErrors.size() == 12) {
                  cleanupErrors.erase(cleanupErrors.begin());
                }
                cleanupErrors.push_back(std::move(error));
              }
            },
            [] { --pendingCleanup; }
        );
      }
  );
  if (local) {
    effect->m_local.emplace(effect->anchor(), *name);
  }
  effect->m_anchor.create(token);
  if (local) {
    effect->m_local->store(staged, effect->m_tree, false, token);
    if (effect->m_previous) {
      effect->m_local->store(destination, *effect->m_previous, true, token);
      effect->m_previousStored = true;
    }
  }
  return effect;
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepare(
    const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
    bool replacement, const std::optional<Location>& historyRoot
) {
  const bool local = destination.uri().starts_with("smb:")
      || destination.uri().starts_with("dav:")
      || destination.uri().starts_with("davs:");
  if (local) {
    return prepareLocal(destination, staged, budget, token, replacement, historyRoot);
  }
  return prepareWithStorage(destination, staged, budget, token, replacement, historyRoot, false);
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepareLocal(
    const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
    bool replacement, const std::optional<Location>& historyRoot
) {
  return prepareWithStorage(destination, staged, budget, token, replacement, historyRoot, true);
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepareMove(
    const Location& source, const Location& destination, const Location& staged, provider_history::Budget& budget,
    const CancelToken& token, bool replacement, const std::optional<Location>& historyRoot
) {
  if (!transferLinkTarget(source, destination)
      || (!source.isNative() && !source.uri().starts_with("sftp:"))
      || (!destination.isNative() && !destination.uri().starts_with("sftp:"))) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.move-namespace"));
  }
  auto parents = containingFolders(source, source.resolve("/"), token);
  auto original = ph::capture(source, budget, token);
  auto effect = prepare(destination, staged, budget, token, replacement, historyRoot);
  if (effect->m_local || !ph::sameContents(original, effect->m_tree)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.source-differs"));
  }
  effect->m_origin = source;
  effect->m_originParents = std::move(parents);
  effect->m_original = std::move(original);
  effect->bindPeer(*source.parent(), token);
  return effect;
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepareMergeSource(
    const Location& source, const Location& destination, provider_history::Budget& budget, const CancelToken& token,
    const std::optional<Location>& historyRoot
) {
  if (!transferLinkTarget(source, destination) || ph::overlaps(source, destination)) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.merge-paths-overlap"));
  }
  auto effect = prepare(source, source, budget, token, false, source.parent());
  if (!effect->m_tree.directory || effect->m_local) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.merge-no-original"));
  }
  effect->m_mergeDestination = destination;
  effect->m_mergeParents = containingFolders(destination, historyRoot, token);
  effect->m_mergeParents.push_back(ph::directoryProof(destination, token));
  effect->bindPeer(destination, token);
  effect->published(token);
  return effect;
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderCopyEffect::prepareMergeCopy(
    const std::shared_ptr<const ProviderCopyEffect>& owner, const Location& source, const Location& destination,
    const Location& staged, provider_history::Budget& budget, const CancelToken& token, bool replacement,
    const std::optional<Location>& historyRoot
) {
  if (!owner || !owner->m_mergeDestination || owner->m_hidden) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.merge-source-missing"));
  }
  const GString relative(g_file_get_relative_path(gioFile(owner->m_destination).get(), gioFile(source).get()));
  if (!relative || !*relative.get()) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.child-outside-merge"));
  }
  const ph::Tree* subtree = &owner->m_tree;
  std::string_view remaining(relative.get());
  while (!remaining.empty()) {
    const auto slash = remaining.find('/');
    const auto name = remaining.substr(0, slash);
    const auto found = std::ranges::find(subtree->children, name, &ph::Tree::name);
    if (found == subtree->children.end()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.child-changed"));
    }
    subtree = &*found;
    remaining = slash == std::string_view::npos ? std::string_view{} : remaining.substr(slash + 1);
  }
  auto effect = prepare(destination, staged, budget, token, replacement, historyRoot);
  if (!ph::sameContents(*subtree, effect->m_tree, false)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.merge-differs"));
  }
  effect->m_mergeOwner = owner;
  return effect;
}

void luciole::ProviderCopyEffect::retireMergedSource(const CancelToken& token) {
  if (!m_mergeDestination || !m_published || m_hidden) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.merge-not-retained"));
  }
  validate(token);
  ph::check(token);
  // Preserve an unconfirmed rename even if the server committed before its reply was lost.
  m_retain = true;
  try {
    ph::move(m_destination, m_anchor.location().child("item"), token);
    m_hidden = true;
    validate(token);
    m_retain = false;
  } catch (...) {
    auto error = currentFileError();
    error.message += inspectionPaths();
    throw FileErrorException(std::move(error));
  }
}

void luciole::ProviderCopyEffect::beforeSourceRemoval(const CancelToken& token) const {
  if (!m_origin || !m_original) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.move-proof-missing"));
  }
  validateOriginParents(token);
  validate(token);
  ph::verify(*m_origin, *m_original, token);
}

void luciole::ProviderCopyEffect::sourceRemoved(const CancelToken& token) {
  m_originRemoved = true;
  m_original.reset();
  validate(token);
}

void luciole::ProviderCopyEffect::published(const CancelToken& token, const std::optional<Location>& previous) {
  if (m_previous) {
    if (!previous) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.overwritten-lost"));
    }
    ph::verify(*previous, *m_previous, token);
    if (!m_local) {
      // An accepted rename can lose its reply. Preserve the anchor after any unconfirmed retention attempt.
      m_retain = true;
      ph::move(*previous, m_anchor.location().child("previous"), token);
      m_previousStored = true;
    }
  }
  validate(token);
  m_published = true;
  m_retain = false;
}

void luciole::ProviderCopyEffect::bindPeer(const Location& parent, const CancelToken& token) {
  m_peer.emplace(parent);
  m_peer->create(token);
}

luciole::Location luciole::ProviderCopyEffect::current() const {
  if (m_originRemoved) {
    return m_atOrigin ? *m_origin : m_destination;
  }
  return m_hidden ? (m_local ? m_local->payload(false) : m_anchor.location().child("item")) : m_destination;
}

std::string luciole::ProviderCopyEffect::inspectionPaths() const {
  const auto target = m_mergeDestination ? *m_mergeDestination : m_destination;
  const auto originalUri = (m_origin ? *m_origin : m_mergeOwner ? m_mergeOwner->m_destination : m_destination).uri();
  if (m_peer) {
    return " "
        + i18n::tr(
               "transfer.remote-undo.inspect-binding", "original", originalUri, "target", target.uri(), "anchor",
               m_anchor.location().uri(), "binding", m_peer->location().uri()
        );
  }
  return " "
      + i18n::tr(
             "transfer.remote-undo.inspect-paths", "original", originalUri, "target", target.uri(), "anchor",
             m_anchor.location().uri()
      );
}

luciole::Location luciole::ProviderCopyEffect::expectedLocation(bool undone) const {
  if (m_origin) {
    return undone ? *m_origin : m_destination;
  }
  return (m_mergeDestination ? !undone : undone) ? m_anchor.location().child("item") : m_destination;
}

void luciole::ProviderCopyEffect::reverseServer(const CancelToken& token, TransferResult& result, bool& changed) {
  const auto from = m_previous ? m_destination : current();
  const auto to = m_previous ? m_anchor.location().child(m_hidden ? "previous" : "item")
      : m_hidden             ? m_destination
                             : m_anchor.location().child("item");
  result.source = from;
  ph::move(from, to, token);
  changed = true;
  result.destination = to;
  if (m_previous) {
    result.children.emplace_back(from, TransferOutcome::Moved);
    result.children.back().destination = to;
    const auto restore = m_anchor.location().child(m_hidden ? "item" : "previous");
    ph::verify(to, m_hidden ? *m_previous : m_tree, token);
    ph::verify(restore, m_hidden ? m_tree : *m_previous, token);
    ph::vacant(m_destination, token);
    ph::move(restore, m_destination, token);
    result.children.emplace_back(restore, TransferOutcome::Moved);
    result.children.back().destination = m_destination;
    result.destination = m_destination;
  }
  m_hidden = !m_hidden;
  validate(token);
  result.outcome = TransferOutcome::Moved;
}

void luciole::ProviderCopyEffect::validatePeerGuard(const CancelToken& token) const {
  if (!m_peer) {
    return;
  }
  if (!m_peer->created()) {
    if (ph::info(m_peer->location(), token, true)) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.binding-unconfirmed"));
    }
    return;
  }
  if (m_peer->marked()) {
    m_peer->verifyMarker(token);
  }
  const auto expected = m_peer->marked() ? std::vector<std::string>{kMarker} : std::vector<std::string>{};
  if (ph::children(m_peer->location(), token, 1) != expected) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.binding-unrecorded"));
  }
}

void luciole::ProviderCopyEffect::cleanupPeerGuard(const CancelToken& token) const {
  if (!m_peer || !m_peer->created()) {
    return;
  }
  validatePeerGuard(token);
  if (m_peer->marked()) {
    ph::erase(m_peer->location().child(kMarker), token);
  }
  ph::erase(m_peer->location(), token);
}

void luciole::ProviderCopyEffect::validateOriginParents(const CancelToken& token) const {
  validatePeerGuard(token);
  for (const auto& parent : m_originParents) {
    if (ph::directoryProof(parent.location, token).attributes != parent.attributes) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.moved-parent-changed"));
    }
  }
}

void luciole::ProviderCopyEffect::validateMove(const CancelToken& token) const {
  validateOriginParents(token);
  ph::verify(current(), m_tree, token);
  if (m_previous) {
    ph::verify(m_atOrigin ? m_destination : m_anchor.location().child("previous"), *m_previous, token);
    ph::vacant(m_atOrigin ? m_anchor.location().child("previous") : *m_origin, token);
  } else {
    ph::vacant(m_atOrigin ? m_destination : *m_origin, token);
  }
}

void luciole::ProviderCopyEffect::reverseMove(const CancelToken& token, TransferResult& result, bool& changed) {
  const auto returnTo = m_atOrigin ? m_destination : *m_origin;
  result.source = current();
  if (m_atOrigin && m_previous) {
    ph::move(m_destination, m_anchor.location().child("previous"), token);
    changed = true;
    result.children.emplace_back(m_destination, TransferOutcome::Moved);
    result.children.back().destination = m_anchor.location().child("previous");
  }
  ph::vacant(returnTo, token);
  ph::move(current(), returnTo, token);
  changed = true;
  result.children.emplace_back(result.source, TransferOutcome::Moved);
  result.children.back().destination = returnTo;
  if (!m_atOrigin && m_previous) {
    ph::verify(m_anchor.location().child("previous"), *m_previous, token);
    ph::vacant(m_destination, token);
    ph::move(m_anchor.location().child("previous"), m_destination, token);
    result.children.emplace_back(m_anchor.location().child("previous"), TransferOutcome::Moved);
    result.children.back().destination = m_destination;
  }
  m_atOrigin = !m_atOrigin;
  validate(token);
  result.destination = returnTo;
  result.outcome = TransferOutcome::Moved;
}

void luciole::ProviderCopyEffect::validateLocal(const CancelToken& token) const {
  m_local->validate(m_previous.has_value(), token);
  if (!m_hidden) {
    ph::verify(m_destination, m_tree, token);
  } else if (m_previous) {
    ph::verify(m_destination, *m_previous, token);
  } else {
    ph::vacant(m_destination, token);
  }
}

void luciole::ProviderCopyEffect::reverseLocal(const CancelToken& token, TransferResult& result, bool& changed) {
  result.source = m_destination;
  if (!m_hidden || m_previous) {
    ph::remove(m_destination, m_hidden ? *m_previous : m_tree, token);
    changed = true;
    result.children.emplace_back(m_destination, TransferOutcome::Moved);
    result.children.back().destination = m_local->payload(m_hidden);
  }
  if (m_hidden || m_previous) {
    const auto source = m_local->payload(!m_hidden);
    ph::vacant(m_destination, token);
    const auto copied = m_local->copyTo(!m_hidden, *m_destination.parent(), token);
    changed = true;
    result.children.emplace_back(source, TransferOutcome::Copied);
    result.children.back().destination = copied;
    if (!transferLocationsEqual(copied, m_destination)) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.publish-wrong-name"));
    }
    ph::Budget budget;
    auto restored = ph::capture(m_destination, budget, token);
    if (!m_local->matches(!m_hidden, restored)) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.restored-changed"));
    }
    (m_hidden ? m_tree : *m_previous) = std::move(restored);
  }
  m_hidden = !m_hidden;
  validate(token);
  result.destination = m_hidden && !m_previous ? m_local->payload(false) : m_destination;
  result.outcome = TransferOutcome::Moved;
}

std::vector<std::string> luciole::ProviderCopyEffect::storageNames() const {
  if (m_originRemoved) {
    return !m_atOrigin && m_previousStored ? std::vector<std::string>{kMarker, "previous"}
                                           : std::vector<std::string>{kMarker};
  }
  if (m_local) {
    auto names = m_local->containers();
    names.insert(names.begin(), kMarker);
    return names;
  }
  if (m_hidden) {
    return {kMarker, "item"};
  }
  return m_previousStored ? std::vector<std::string>{kMarker, "previous"} : std::vector<std::string>{kMarker};
}

void luciole::ProviderCopyEffect::validateParents(const CancelToken& token) const {
  for (const auto& parent : m_parents) {
    if (ph::directoryProof(parent.location, token).attributes != parent.attributes) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.parent-changed"));
    }
  }
}

void luciole::ProviderCopyEffect::validate(const CancelToken& token) const {
  validateParents(token);
  if (m_mergeDestination) {
    validatePeerGuard(token);
    for (const auto& parent : m_mergeParents) {
      if (ph::directoryProof(parent.location, token).attributes != parent.attributes) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.merge-parent-changed"));
      }
    }
  }
  m_anchor.verifyMarker(token);
  const auto names = ph::children(m_anchor.location(), token, m_local ? 3 : 2);
  if (names != storageNames() || (m_previous && !m_previousStored)) {
    throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.unknown-entries"));
  }
  if (m_originRemoved) {
    validateMove(token);
    return;
  }
  if (m_local) {
    validateLocal(token);
    return;
  }
  ph::verify(current(), m_tree, token);
  if (m_previous) {
    ph::verify(m_hidden ? m_destination : m_anchor.location().child("previous"), *m_previous, token);
    ph::vacant(m_anchor.location().child(m_hidden ? "previous" : "item"), token);
  } else {
    ph::vacant(m_hidden ? m_destination : m_anchor.location().child("item"), token);
  }
}

void luciole::ProviderCopyEffect::cleanup() const {
  if (!m_anchor.created()) {
    if (m_anchor.attempted()) {
      CleanupDeadline deadline;
      if (!m_local) {
        validateParents(deadline.token);
      }
      if (ph::info(m_anchor.location(), deadline.token, true)) {
        throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.storage-unconfirmed"));
      }
    }
    return;
  }
  if (m_retain) {
    throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.retained-incomplete"));
  }
  CleanupDeadline deadline;
  validatePeerGuard(deadline.token);
  if (!m_local) {
    validateParents(deadline.token);
  }
  if (!m_anchor.marked()) {
    if (!ph::children(m_anchor.location(), deadline.token, 1).empty()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.unverified-remains"));
    }
  } else {
    m_anchor.verifyMarker(deadline.token);
    if (ph::children(m_anchor.location(), deadline.token, m_local ? 3 : 2) != storageNames()) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.unrecorded-kept"));
    }
    if (m_local) {
      m_local->remove(deadline.token);
    } else if (
        (m_originRemoved && !m_atOrigin && m_previousStored) || (!m_originRemoved && (m_hidden || m_previousStored))
    ) {
      const auto location = m_anchor.location().child(m_hidden ? "item" : "previous");
      const auto& proof = m_hidden ? m_tree : *m_previous;
      ph::verify(location, proof, deadline.token);
      ph::remove(location, proof, deadline.token);
    }
    m_anchor.verifyMarker(deadline.token);
    ph::erase(m_anchor.location().child(kMarker), deadline.token);
  }
  ph::erase(m_anchor.location(), deadline.token);
  cleanupPeerGuard(deadline.token);
}

bool luciole::ProviderCopyEffect::usesMount(const HistoryMount& mount) const {
  return mount.contains(m_destination)
      || mount.contains(anchor())
      || (m_origin && mount.contains(*m_origin))
      || (m_peer && mount.contains(m_peer->location()))
      || (m_mergeDestination && mount.contains(*m_mergeDestination));
}

bool luciole::ProviderCopyEffect::confirmUnchanged() const {
  try {
    CleanupDeadline deadline;
    // Prove the entire old state, including both versions for replacement replay.
    validate(deadline.token);
    return true;
  } catch (...) {
    return false;
  }
}

void luciole::ProviderCopyEffect::reverse(const CancelToken& token, TransferResult& result, bool& changed) {
  if (m_origin) {
    reverseMove(token, result, changed);
  } else if (m_local) {
    reverseLocal(token, result, changed);
  } else {
    reverseServer(token, result, changed);
  }
}

bool luciole::ProviderCopyEffect::cleanupPending() { return pendingCleanup.load() != 0; }
std::vector<luciole::FileError> luciole::ProviderCopyEffect::takeCleanupErrors() {
  const std::scoped_lock lock(cleanupMutex);
  return std::exchange(cleanupErrors, {});
}
