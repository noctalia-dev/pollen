#include "operations/history/provider_copy_receipt.h"

#include "i18n/i18n.h"
#include "operations/history/provider_copy_effect.h"

#include <algorithm>
#include <mutex>
#include <utility>

struct luciole::ProviderCopyReceipt::State {
  std::mutex mutex;
  std::vector<std::shared_ptr<ProviderCopyEffect>> effects;
  std::uint64_t generation = 0;
  TransferAction action = TransferAction::Copy;
};

bool luciole::ProviderCopyReceipt::usesMount(const HistoryMount& mount) const {
  return std::ranges::any_of(m_state->effects, [&](const auto& effect) { return effect->usesMount(mount); });
}
luciole::ProviderCopyReceipt::ProviderCopyReceipt(std::shared_ptr<State> state, std::uint64_t generation)
    : CopyReceipt(state->action), m_state(std::move(state)), m_generation(generation) {}

std::shared_ptr<const luciole::CopyReceipt> luciole::ProviderCopyReceipt::capture(
    const std::vector<std::shared_ptr<ProviderCopyEffect>>& effects, const CancelToken& token, TransferAction action
) {
  if (effects.empty() || effects.size() > 128 || action == TransferAction::Move) {
    return {};
  }
  auto state = std::make_shared<State>();
  state->action = action;
  std::vector<Location> destinations;
  destinations.reserve(effects.size());
  try {
    for (const auto& effect : effects) {
      const auto& destination = effect->destination();
      if (!effect->isPublished()
          || effect->origin()
          || effect->mergeSource()
          || effect->mergeOwner()
          || std::ranges::any_of(destinations, [&](const Location& earlier) {
               return transferLocationsEqual(destination, earlier)
                   || transferLocationInside(destination, earlier)
                   || transferLocationInside(earlier, destination);
             })) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.selection-no-history"));
      }
      effect->validate(token);
      destinations.push_back(destination);
    }
  } catch (...) {
    for (const auto& effect : effects) {
      effect->preserveInactive();
    }
    throw;
  }
  state->effects = effects;
  return std::shared_ptr<const CopyReceipt>(new ProviderCopyReceipt(std::move(state), 0));
}

std::size_t luciole::ProviderCopyReceipt::size() const { return m_state->effects.size(); }

std::vector<luciole::TransferResult> luciole::ProviderCopyReceipt::failureResults(const FileError& error) const {
  std::vector<TransferResult> results;
  for (const auto& effect : m_state->effects) {
    auto value = error;
    value.message += " "
        + i18n::tr("transfer.remote-undo.inspect-anchor", "path", effect->destination().uri(), "anchor",
                   effect->anchor().uri());
    results.emplace_back(effect->destination(), TransferOutcome::Failed, std::move(value));
  }
  return results;
}

std::vector<luciole::TransferResult> luciole::ProviderCopyReceipt::unconfirmed(const FileError& error) const {
  const std::unique_lock lock(m_state->mutex, std::try_to_lock);
  if (lock.owns_lock() && m_generation == m_state->generation) {
    for (const auto& effect : m_state->effects) {
      if (effect->storedLocally()) {
        effect->preserveAll();
      }
      effect->preserveInactive();
    }
  }
  return failureResults(error);
}

luciole::CopyReplayResult
luciole::ProviderCopyReceipt::reverse(const CancelToken& token, std::atomic<std::size_t>& completed) const {
  CopyReplayResult reply;
  for (const auto& effect : m_state->effects) {
    reply.results.emplace_back(effect->destination(), TransferOutcome::Skipped);
  }
  const std::unique_lock lock(m_state->mutex, std::try_to_lock);
  try {
    if (!lock.owns_lock()) {
      throwFileError(FileErrorKind::Other, i18n::tr("transfer.remote-undo.in-use"));
    }
    if (m_generation != m_state->generation) {
      throwFileError(FileErrorKind::Changed, i18n::tr("transfer.remote-undo.stale"));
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
      for (const auto& effect : m_state->effects) {
        effect->preserveInactive();
      }
    }
    completed.store(size());
    return reply;
  }
  bool stopped = false, applied = false;
  for (std::size_t i = 0; i < size(); ++i) {
    auto& item = *m_state->effects[i];
    auto& result = reply.results[i];
    result.source = item.replacing() ? item.destination() : item.current();
    if (stopped) {
      result.error = FileError{FileErrorKind::Other, i18n::tr("transfer.remote-undo.not-attempted")};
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
        // A failed provider reply can follow a committed mutation. Do not assume zero effects.
        uncertain = !item.confirmUnchanged();
      }
      reply.retireHistory = applied || uncertain || provider_history::invalidates(error);
      if (reply.retireHistory) {
        ++m_state->generation;
        for (const auto& effect : m_state->effects) {
          if (uncertain) {
            effect->preserveAll();
          }
          effect->preserveInactive();
        }
      }
      error.message += " "
          + i18n::tr("transfer.remote-undo.inspect-anchor", "path", item.destination().uri(), "anchor",
                     item.anchor().uri());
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
    reply.receipt = std::shared_ptr<const CopyReceipt>(new ProviderCopyReceipt(m_state, m_state->generation));
  }
  return reply;
}
