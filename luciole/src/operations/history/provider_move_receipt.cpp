#include "operations/history/provider_move_receipt.h"

#include "i18n/i18n.h"
#include "operations/history/provider_copy_effect.h"

#include <algorithm>
#include <mutex>
#include <utility>

struct luciole::ProviderMoveReceipt::State {
  std::mutex mutex;
  std::vector<std::shared_ptr<ProviderCopyEffect>> effects;
  std::uint64_t generation = 0;
};

bool luciole::ProviderMoveReceipt::usesMount(const HistoryMount& mount) const {
  return std::ranges::any_of(m_state->effects, [&](const auto& effect) { return effect->usesMount(mount); });
}
luciole::ProviderMoveReceipt::ProviderMoveReceipt(std::shared_ptr<State> state, std::uint64_t generation, bool atOrigin)
    : m_state(std::move(state)), m_generation(generation), m_atOrigin(atOrigin) {}

std::shared_ptr<const luciole::MoveReceipt> luciole::ProviderMoveReceipt::capture(
    const std::vector<std::shared_ptr<ProviderCopyEffect>>& effects, const CancelToken& token
) {
  if (effects.empty() || effects.size() > 128) {
    return {};
  }
  std::vector<Location> paths;
  paths.reserve(effects.size() * 2);
  try {
    for (const auto& effect : effects) {
      const auto& item = *effect;
      const bool moved = item.movedAway();
      const bool mergedSource = item.mergeSource() && item.hidden() && !item.origin();
      const bool mergedCopy = item.mergeOwner() && !item.hidden() && !item.origin();
      if (!item.isPublished() || (!moved && !mergedSource && !mergedCopy)) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.move-proof-incomplete"));
      }
      if (mergedCopy && !std::ranges::any_of(effects, [&](const auto& owner) {
            return owner == item.mergeOwner() && owner->mergeSource();
          })) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.merge-proof-missing"));
      }
      const auto original = moved ? *item.origin() : item.destination();
      if (moved && provider_history::overlaps(original, item.destination())) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.move-self-overlap"));
      }
      for (const auto& path : paths) {
        if (provider_history::overlaps(path, original)
            || (moved && provider_history::overlaps(path, item.destination()))) {
          throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.remote-undo.move-overlap-effects"));
        }
      }
      item.validate(token);
      paths.push_back(original);
      if (moved) {
        paths.push_back(item.destination());
      }
    }
  } catch (...) {
    for (const auto& effect : effects) {
      effect->preserveInactive();
    }
    throw;
  }
  auto state = std::make_shared<State>();
  state->effects = effects;
  // Source trees are restored/retained before their destination copies change in either direction.
  std::stable_partition(state->effects.begin(), state->effects.end(), [](const auto& effect) {
    return effect->mergeSource();
  });
  return std::shared_ptr<const MoveReceipt>(new ProviderMoveReceipt(std::move(state), 0, false));
}

std::size_t luciole::ProviderMoveReceipt::size() const { return m_state->effects.size(); }
std::vector<luciole::TransferResult> luciole::ProviderMoveReceipt::failureResults(const FileError& error) const {
  std::vector<TransferResult> results;
  results.reserve(size());
  for (const auto& effect : m_state->effects) {
    auto detail = error;
    detail.message += effect->inspectionPaths();
    results.emplace_back(effect->expectedLocation(m_atOrigin), TransferOutcome::Failed, std::move(detail));
  }
  return results;
}
std::vector<luciole::TransferResult> luciole::ProviderMoveReceipt::unconfirmed(const FileError& error) const {
  const std::unique_lock lock(m_state->mutex, std::try_to_lock);
  if (lock.owns_lock() && m_generation == m_state->generation) {
    ++m_state->generation;
    for (const auto& effect : m_state->effects) {
      effect->preserveAll();
    }
  }
  auto results = failureResults(error);
  for (std::size_t i = 0; i < size(); ++i) {
    results[i].outcome = TransferOutcome::Partial;
  }
  return results;
}

luciole::MoveReplayResult
luciole::ProviderMoveReceipt::reverse(const CancelToken& token, std::atomic<std::size_t>& completed) const {
  MoveReplayResult reply;
  reply.results.reserve(size());
  const std::unique_lock lock(m_state->mutex, std::try_to_lock);
  try {
    if (!lock.owns_lock()) {
      throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.move-in-use"));
    }
    if (m_generation != m_state->generation) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.move-stale"));
    }
    for (const auto& effect : m_state->effects) {
      effect->validate(token);
    }
  } catch (...) {
    const auto error = currentFileError();
    reply.results = failureResults(error);
    if (error.kind == FileErrorKind::Cancelled) {
      for (auto& result : reply.results) {
        result.outcome = TransferOutcome::Cancelled;
      }
    }
    reply.retireHistory = provider_history::invalidates(error);
    if (reply.retireHistory && lock.owns_lock() && m_generation == m_state->generation) {
      ++m_state->generation;
      for (const auto& effect : m_state->effects) {
        effect->preserveAll();
      }
    }
    completed.store(size());
    return reply;
  }
  bool stopped = false, applied = false;
  for (const auto& effect : m_state->effects) {
    auto& item = *effect;
    reply.results.emplace_back(item.current(), TransferOutcome::Skipped);
    auto& result = reply.results.back();
    if (stopped) {
      result.error = FileError{FileErrorKind::Other, i18n::tr("transfer.remote-undo.move-not-attempted")};
      completed.fetch_add(1);
      continue;
    }
    bool attempted = false, moved = false;
    try {
      item.validate(token);
      provider_history::check(token);
      attempted = true;
      item.reverse(token, result, moved);
      applied |= moved;
    } catch (...) {
      applied |= moved;
      auto error = currentFileError();
      bool uncertain = attempted && !moved;
      if (uncertain) {
        uncertain = !item.confirmUnchanged();
      }
      reply.retireHistory = applied || uncertain || provider_history::invalidates(error);
      if (reply.retireHistory) {
        ++m_state->generation;
        for (const auto& other : m_state->effects) {
          other->preserveAll();
        }
      }
      error.message += item.inspectionPaths();
      result.error = std::move(error);
      result.outcome = moved || uncertain ? TransferOutcome::Partial
          : token.cancelled()             ? TransferOutcome::Cancelled
                                          : TransferOutcome::Failed;
      stopped = true;
    }
    completed.fetch_add(1);
  }
  if (!stopped) {
    ++m_state->generation;
    reply.receipt =
        std::shared_ptr<const MoveReceipt>(new ProviderMoveReceipt(m_state, m_state->generation, !m_atOrigin));
  }
  return reply;
}
