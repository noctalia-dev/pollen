#pragma once

#include "fs/cancel_token.h"
#include "operations/history/provider_copy_effect.h"
#include "operations/transfer/transfer_service.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace luciole {
  struct ProviderNode;
  // Collects the proofs that Undo of a provider transfer needs. History is optional: when one proof cannot be made,
  // collection stops for the whole job and the transfer goes on.
  class ProviderRemoteHistory {
  public:
    // `request` must outlive this object.
    explicit ProviderRemoteHistory(const TransferRequest& request) : m_request(request) {}
    // Starts collecting unless the selection is too large or its Moves overlap.
    void begin();
    void disable();
    bool collecting() const { return m_collecting; }

    // Null when the item gets no history. Throws only when the source of a merge changed.
    std::shared_ptr<ProviderCopyEffect> prepare(
        const ProviderNode& node, const Location& target, const Location& item, bool replacing, const CancelToken& token
    );
    // Null, with the collection stopped, when the source folder cannot be kept.
    std::shared_ptr<ProviderCopyEffect>
    prepareMergeSource(const Location& source, const Location& target, const CancelToken& token);
    void record(std::shared_ptr<ProviderCopyEffect> proof) { m_effects.push_back(std::move(proof)); }
    // Records a Move whose source is gone. Failure only ends the history.
    void recordMoved(const std::shared_ptr<ProviderCopyEffect>& proof, const CancelToken& token);
    // The same for an item that one rename published and removed.
    void recordRenamed(const std::shared_ptr<ProviderCopyEffect>& proof, const CancelToken& token);

    // End the collection. `count` is the number of items that need an effect, unless the job did not complete.
    std::shared_ptr<const CopyReceipt> takeCopyReceipt(std::optional<std::size_t> count, const CancelToken& token);
    std::shared_ptr<const MoveReceipt> takeMoveReceipt(
        std::optional<std::size_t> count, const std::vector<std::shared_ptr<ProviderCopyEffect>>& mergeSources,
        const CancelToken& token
    );

  private:
    const TransferRequest& m_request;
    bool m_collecting = false;
    provider_history::Budget m_budget;
    std::vector<std::shared_ptr<ProviderCopyEffect>> m_effects;
  };
} // namespace luciole
