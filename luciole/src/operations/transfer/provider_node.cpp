#include "operations/transfer/provider_node.h"

#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/transfer/transfer_copy.h"

#include <algorithm>

std::optional<std::size_t> luciole::ProviderNode::copiedCount() const {
  if (result.error
      || (result.outcome != TransferOutcome::Copied
          && result.outcome != TransferOutcome::Linked
          && result.outcome != TransferOutcome::Skipped)) {
    return std::nullopt;
  }
  std::size_t count = !merged && result.outcome != TransferOutcome::Skipped ? 1 : 0;
  for (const auto& child : children) {
    const auto copied = child->copiedCount();
    if (!copied) {
      return std::nullopt;
    }
    count += *copied;
  }
  return count;
}

bool luciole::ProviderNode::matchesCreated(transfer::Tree& proof) const {
  if (!publication
      || !sameFileRevision(*publication, proof.metadata)
      || created != S_ISDIR(proof.metadata.st_mode)
      || proof.children.size() != children.size()) {
    return false;
  }
  // The source listing is sorted, but the native history walk follows readdir order.
  std::ranges::sort(proof.children, {}, &transfer::Tree::name);
  for (std::size_t i = 0; i < children.size(); ++i) {
    const auto& child = *children[i];
    if (child.result.outcome != TransferOutcome::Copied
        || !child.result.destination
        || child.result.destination->basename() != proof.children[i].name
        || !child.matchesCreated(proof.children[i])) {
      return false;
    }
  }
  return true;
}

bool luciole::ProviderNode::fullyCopied() const {
  return result.outcome == TransferOutcome::Copied
      && !result.error
      && std::ranges::all_of(children, [](const auto& child) { return child->fullyCopied(); });
}

void luciole::ProviderNode::markMoved() {
  if (result.outcome == TransferOutcome::Copied) {
    result.outcome = TransferOutcome::Moved;
  }
  result.children.clear();
  for (auto& child : children) {
    child->markMoved();
    result.children.push_back(child->result);
  }
}

void luciole::ProviderNode::releaseMerge() {
  mergeOwner.reset();
  mergeSource.reset();
  for (auto& child : children) {
    child->releaseMerge();
  }
}

std::optional<std::size_t> luciole::ProviderNode::moveCount() const {
  if (result.error) {
    return {};
  }
  if (result.outcome == TransferOutcome::Skipped && !mergeOwner) {
    return 0;
  }
  if (result.outcome != TransferOutcome::Moved || (merged && !mergeOwner && (!mergeSource || !mergeRetired))) {
    return {};
  }
  std::size_t count = mergeSource || !merged ? 1 : 0;
  for (const auto& child : children) {
    const auto part = child->moveCount();
    if (!part) {
      return {};
    }
    count += *part;
  }
  return count;
}

void luciole::ProviderNode::refreshMerge() {
  if (merged) {
    result.children.clear();
    std::optional<FileError> partialError;
    for (const auto& child : children) {
      child->refreshMerge();
      result.children.push_back(child->result);
      if (child->result.outcome == TransferOutcome::Partial) {
        result.outcome = TransferOutcome::Partial;
        if (!partialError && child->result.error) {
          partialError = child->result.error;
        }
      }
    }
    if (partialError) {
      if (!result.error
          || result.error->message == i18n::tr(kIncompleteMergeKey)
          || result.error->message == i18n::tr(kRetainedMergeSourceKey)) {
        result.error = std::move(partialError);
      } else if (!result.error->message.contains(partialError->message)) {
        result.error->kind = partialError->kind;
        result.error->message += " " + partialError->message;
      }
    }
  }
}

std::size_t luciole::ProviderNode::retries() const {
  if (result.retryable) {
    return 1;
  }
  std::size_t count = 0;
  for (const auto& child : children) {
    count += child->retries();
  }
  return count;
}
