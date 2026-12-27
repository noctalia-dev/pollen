#include "operations/transfer/provider_remote_history.h"

#include "fs/file_error.h"
#include "fs/transfer_types.h"
#include "operations/history/provider_copy_receipt.h"
#include "operations/history/provider_move_receipt.h"
#include "operations/transfer/provider_node.h"
#include "operations/transfer/provider_tree.h"

#include <utility>

void luciole::ProviderRemoteHistory::begin() {
  m_collecting = true;
  if (m_request.action != TransferAction::Move) {
    return;
  }
  std::vector<Location> paths;
  paths.reserve(m_request.sources.size() <= 128 ? m_request.sources.size() * 2 : 0);
  m_collecting = !m_request.sources.empty() && m_request.sources.size() <= 128;
  for (const auto& source : m_request.sources) {
    if (!m_collecting) {
      break;
    }
    const auto name = source.basename();
    if (!name || !provider_tree::validName(*name) || !transferLinkTarget(source, m_request.destination)) {
      m_collecting = false;
      break;
    }
    for (const auto& path : {source, m_request.destination.child(*name)}) {
      for (const auto& previous : paths) {
        if (provider_history::overlaps(path, previous)) {
          m_collecting = false;
          break;
        }
      }
      paths.push_back(path);
    }
  }
}

void luciole::ProviderRemoteHistory::disable() {
  m_collecting = false;
  // Keep proofs alive until all forward effects finish, even when optional history becomes unavailable.
  for (const auto& effect : m_effects) {
    effect->preserveInactive();
  }
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderRemoteHistory::prepare(
    const ProviderNode& node, const Location& target, const Location& item, bool replacing, const CancelToken& token
) {
  if (!m_collecting) {
    return {};
  }
  try {
    if (m_effects.size() < 128) {
      if (node.mergeOwner) {
        return ProviderCopyEffect::prepareMergeCopy(
            node.mergeOwner, node.source, target, item, m_budget, token, replacing, m_request.destination
        );
      }
      return m_request.action == TransferAction::Move
          ? ProviderCopyEffect::prepareMove(
                node.source, target, item, m_budget, token, replacing, m_request.destination
            )
          : ProviderCopyEffect::prepare(target, item, m_budget, token, replacing, m_request.destination);
    }
  } catch (const FileErrorException& error) {
    if (node.mergeOwner && error.error().kind == FileErrorKind::Changed) {
      throw;
    }
  }
  disable();
  return {};
}

std::shared_ptr<luciole::ProviderCopyEffect> luciole::ProviderRemoteHistory::prepareMergeSource(
    const Location& source, const Location& target, const CancelToken& token
) {
  try {
    return ProviderCopyEffect::prepareMergeSource(source, target, m_budget, token, m_request.destination);
  } catch (const FileErrorException&) {
    disable();
    return {};
  }
}

void luciole::ProviderRemoteHistory::recordMoved(
    const std::shared_ptr<ProviderCopyEffect>& proof, const CancelToken& token
) {
  if (!proof || !m_collecting) {
    return;
  }
  try {
    proof->sourceRemoved(token);
    m_effects.push_back(proof);
  } catch (const FileErrorException&) {
    proof->preserveInactive();
    disable();
  }
}

void luciole::ProviderRemoteHistory::recordRenamed(
    const std::shared_ptr<ProviderCopyEffect>& proof, const CancelToken& token
) {
  if (!proof || !m_collecting) {
    return;
  }
  try {
    proof->published(token);
  } catch (const FileErrorException&) {
    proof->preserveInactive();
    disable();
    return;
  }
  recordMoved(proof, token);
}

std::shared_ptr<const luciole::CopyReceipt>
luciole::ProviderRemoteHistory::takeCopyReceipt(std::optional<std::size_t> count, const CancelToken& token) {
  auto effects = std::move(m_effects);
  const bool complete = std::exchange(m_collecting, false) && count && *count == effects.size();
  if (complete) {
    try {
      return ProviderCopyReceipt::capture(effects, token, m_request.action);
    } catch (const FileErrorException&) { /* Optional history does not change completed copy outcomes. */
    }
  }
  for (const auto& effect : effects) {
    effect->preserveInactive();
  }
  return {};
}

std::shared_ptr<const luciole::MoveReceipt> luciole::ProviderRemoteHistory::takeMoveReceipt(
    std::optional<std::size_t> count, const std::vector<std::shared_ptr<ProviderCopyEffect>>& mergeSources,
    const CancelToken& token
) {
  auto effects = std::move(m_effects);
  effects.insert(effects.end(), mergeSources.begin(), mergeSources.end());
  const bool complete = std::exchange(m_collecting, false) && count && *count == effects.size();
  if (complete) {
    try {
      if (auto receipt = ProviderMoveReceipt::capture(effects, token)) {
        return receipt;
      }
    } catch (const FileErrorException&) { /* Optional capture leaves completed Move effects intact. */
    }
  }
  for (const auto& effect : effects) {
    effect->preserveInactive();
  }
  return {};
}
