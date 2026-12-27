#pragma once

#include "fs/cancel_token.h"
#include "fs/transfer_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace luciole {
  struct CopyStorage;
  class HistoryRevisions;
  class HistoryMount;
  namespace transfer {
    struct Tree;
  }
  class CopyReceipt;
  struct CopyReplayResult {
    std::vector<TransferResult> results;
    std::shared_ptr<const CopyReceipt> receipt;
    bool retireHistory = false;
  };
  // Worker-only proof captured from a private, unpublished copy, then checked after publication.
  class CopyEffect {
  public:
    static std::shared_ptr<const CopyEffect> prepare(
        const Location& destination, int parent, int stage, bool replacing, std::size_t& remaining,
        const CancelToken& token, std::shared_ptr<HistoryRevisions> revisions = {}
    );
    std::shared_ptr<const CopyEffect> published(int from, int retentionParent = -1) const;
    bool replacing() const { return m_previous != nullptr; }
    std::vector<Location> retainForRecovery() const;
    bool usesMount(const HistoryMount& mount) const;

    // For Move records, which keep and move single items this way. `parents` names folders that are not at their
    // place yet, by URI, with an open descriptor of each.
    static std::shared_ptr<const CopyEffect> prepareAt(
        const Location& destination, int parent, int from, const std::string& name, std::size_t& remaining,
        const CancelToken& token, std::shared_ptr<HistoryRevisions> revisions,
        const std::map<std::string, int>& parents = {}
    );
    const Location& destination() const { return m_destination; }
    const std::shared_ptr<const transfer::Tree>& tree() const { return m_tree; }
    const std::shared_ptr<const CopyEffect>& previous() const { return m_previous; }
    // Whether the item is in private storage instead of at its destination.
    bool hidden() const { return m_hidden; }
    int item() const;
    int parent() const;
    std::shared_ptr<HistoryRevisions> revisions() const;
    Location currentLocation() const;
    // Held during a replay, so that two records sharing an item cannot replay at once.
    std::mutex& mutex() const;
    // False once another effect moved the item.
    bool ownsProof() const;
    void validate(const CancelToken& token, const std::map<std::string, int>& parents = {}) const;
    void vacant() const;
    // Each returns the effect for the item's new place and leaves this one without a valid proof. `changed` is set as
    // soon as the item moved. A `retentionParent` holds the private folder instead of the item's own parent.
    std::shared_ptr<const CopyEffect> retainedFrom(int from, const std::string& name, int retentionParent = -1) const;
    std::shared_ptr<const CopyEffect> restoreTo(const Location& destination, int target, bool& changed) const;
    std::shared_ptr<const CopyEffect>
    storeTo(const Location& folder, int target, bool& changed, int retentionParent = -1) const;
    // Accepts the entries that recorded effects moved into or out of a merged folder.
    std::shared_ptr<const CopyEffect> refreshFolder(bool empty, std::size_t& remaining, const CancelToken& token) const;
    // The same item with contents that recorded effects changed.
    std::shared_ptr<const CopyEffect> withTree(
        std::shared_ptr<const transfer::Tree> tree, const CancelToken& token, const std::map<std::string, int>& parents
    ) const;

  private:
    // Undo and Redo of a replacing copy exchange the storage of two effects in one step.
    friend class CopyReceipt;
    CopyEffect(
        Location destination, std::shared_ptr<CopyStorage> storage, std::shared_ptr<const transfer::Tree> tree,
        bool hidden, std::shared_ptr<const CopyEffect> previous = {}
    );
    void verifyAt(const CopyEffect& actual, const CancelToken& token) const;
    std::shared_ptr<const CopyEffect>
    afterMove(bool hidden, const std::map<std::string, int>& parents = {}, bool exchanged = false) const;
    Location m_destination;
    std::shared_ptr<CopyStorage> m_storage;
    std::shared_ptr<const transfer::Tree> m_tree;
    bool m_hidden;
    std::uint64_t m_generation;
    std::shared_ptr<const CopyEffect> m_previous;
  };
  // One bounded selection. Undo retains unchanged copies privately; Redo publishes the same items.
  class CopyReceipt {
  public:
    CopyReceipt() = default;
    virtual ~CopyReceipt() = default;
    static std::shared_ptr<const CopyReceipt> capture(
        const std::vector<std::shared_ptr<const CopyEffect>>& effects, TransferAction action, const CancelToken& token
    );
    // Application history reverses incoming effects without retaining overwritten originals.
    static std::shared_ptr<const CopyReceipt> withoutPredecessors(std::shared_ptr<const CopyReceipt> receipt);
    static std::vector<std::shared_ptr<const CopyEffect>> checkpoint(
        const std::vector<std::shared_ptr<const CopyEffect>>& effects, const Location& destination,
        TransferAction action, const CancelToken& token
    );
    virtual CopyReplayResult reverse(const CancelToken& token, std::atomic<std::size_t>& completed) const;
    virtual std::vector<TransferResult> unconfirmed(const FileError& error) const;
    virtual std::size_t size() const { return m_effects.size(); }
    virtual bool usesMount(const HistoryMount& mount) const;
    TransferAction action() const { return m_action; }
    static bool cleanupPending();
    static std::vector<FileError> takeCleanupErrors();

  protected:
    explicit CopyReceipt(TransferAction action) : m_action(action) {}

  private:
    friend class CopiedMoveReceipt;
    static std::shared_ptr<const CopyEffect> restoreParent(
        const std::shared_ptr<const CopyEffect>& effect, const std::vector<std::shared_ptr<const CopyEffect>>& children,
        const CancelToken& token
    );
    CopyReplayResult reverseImpl(
        const CancelToken& token, std::atomic<std::size_t>& completed, const std::map<std::string, int>& parents,
        int retentionParent, bool captureInverse
    ) const;
    void retainIncomplete(std::vector<TransferResult>& results) const;
    std::vector<std::shared_ptr<const CopyEffect>> m_effects;
    TransferAction m_action = TransferAction::Copy;
    std::shared_ptr<HistoryRevisions> m_revisions;
    std::uint64_t m_generation = 0;
  };
} // namespace luciole
