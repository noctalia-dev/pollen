#pragma once

#include "fs/gio_interop.h"
#include "fs/location.h"
#include "fs/transfer_types.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace luciole {
  class ProviderCopyEffect;
  namespace transfer {
    struct Tree;
  }
  // One item of a provider transfer, with the children it was merged into the destination by.
  struct ProviderNode {
    static constexpr const char* kIncompleteMergeKey = "transfer.provider.partial-contents";
    static constexpr const char* kRetainedMergeSourceKey = "transfer.provider.merge-source-remains";

    Location source, parent;
    TransferResult result;
    GioPtr<GFileInfo> captured, destinationStamp;
    std::unique_ptr<struct stat> publication;
    std::vector<std::unique_ptr<ProviderNode>> children;
    // `created` marks a destination folder this job made to publish a device folder item by item. Items `inCreated`
    // are copied, then their history and source removal are handled once by the outermost created folder.
    bool merged = false, published = false, mergeRetired = false, created = false, inCreated = false;
    std::shared_ptr<ProviderCopyEffect> mergeSource, mergeOwner;
    std::size_t sourceIndex;
    ProviderNode(Location dataSource, Location parentDir, std::size_t index)
        : source(std::move(dataSource)), parent(std::move(parentDir)), result(this->source), sourceIndex(index) {}

    // Items copied or moved in this tree, or nothing unless all of it completed.
    std::optional<std::size_t> copiedCount() const;
    std::optional<std::size_t> moveCount() const;
    std::size_t retries() const;
    bool fullyCopied() const;
    // Whether a created folder holds exactly what this job published in it.
    bool matchesCreated(transfer::Tree& proof) const;
    void markMoved();
    void releaseMerge();
    // Rebuilds the results of merged folders after a later failure changed a child's.
    void refreshMerge();
  };
} // namespace luciole
