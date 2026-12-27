#pragma once

#include "fs/transfer_types.h"
#include "operations/transfer/transfer_service.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace luciole {
  class TransferMeter;
  namespace transfer {
    struct Node;
    struct Work;
  } // namespace transfer
  // The items of one job between native folders. Keeps what Retry needs to continue where an item failed.
  class NativeTransfer {
  public:
    std::vector<TransferResult> run(const TransferRequest& request, transfer::Work& work, TransferMeter& meter);
    // Runs the retryable items again and updates their `outcomes` of the last attempt.
    std::vector<TransferResult>
    retry(std::vector<TransferResult> outcomes, TransferAction action, transfer::Work& work, TransferMeter& meter);
    std::size_t retryable() const;
    bool hasRetryableSource(std::size_t index) const;

    // Items copied, linked or moved, also inside merged folders. Nothing unless the whole job completed.
    std::optional<std::size_t> completedCopies(const std::vector<TransferResult>& outcomes) const;
    struct MoveCounts {
      std::size_t items = 0;
      // Source folders merged into existing ones.
      std::size_t merged = 0;
    };
    std::optional<MoveCounts> completedMoves(const std::vector<TransferResult>& outcomes) const;

  private:
    void finish(TransferAction action, transfer::Work& work, std::vector<TransferResult>& outcomes);
    // By source index. Empty for sources that never started.
    std::vector<std::shared_ptr<transfer::Node>> m_nodes;
  };
  FileError transferCancelledError();
} // namespace luciole
