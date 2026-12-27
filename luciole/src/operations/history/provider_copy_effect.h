#pragma once

#include "operations/history/provider_copy_proof.h"
#include "operations/history/provider_local_copies.h"
#include "operations/history/provider_marker_folder.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  class HistoryMount;
  struct TransferResult;
  // One item a job published through a provider: the proof of its contents, the private folder that keeps the version
  // Undo or Redo needs next, and where the item is now. The last owner's release checks and removes that folder on a
  // worker, and leaves it in place when its contents are unexpected.
  class ProviderCopyEffect {
  public:
    static std::shared_ptr<ProviderCopyEffect> prepare(
        const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
        bool replacement = false, const std::optional<Location>& historyRoot = std::nullopt
    );
    // Use owner-only local retained copies when server permissions cannot supply private history storage.
    static std::shared_ptr<ProviderCopyEffect> prepareLocal(
        const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
        bool replacement = false, const std::optional<Location>& historyRoot = std::nullopt
    );
    // Provider Move capture verifies both the original source and the staged destination contents.
    static std::shared_ptr<ProviderCopyEffect> prepareMove(
        const Location& source, const Location& destination, const Location& staged, provider_history::Budget& budget,
        const CancelToken& token, bool replacement = false, const std::optional<Location>& historyRoot = std::nullopt
    );
    // Merge Moves retain the original source tree and record only changed destination children.
    static std::shared_ptr<ProviderCopyEffect> prepareMergeSource(
        const Location& source, const Location& destination, provider_history::Budget& budget, const CancelToken& token,
        const std::optional<Location>& historyRoot = std::nullopt
    );
    static std::shared_ptr<ProviderCopyEffect> prepareMergeCopy(
        const std::shared_ptr<const ProviderCopyEffect>& owner, const Location& source, const Location& destination,
        const Location& staged, provider_history::Budget& budget, const CancelToken& token, bool replacement,
        const std::optional<Location>& historyRoot = std::nullopt
    );
    void retireMergedSource(const CancelToken& token);
    void beforeSourceRemoval(const CancelToken& token) const;
    void sourceRemoved(const CancelToken& token);
    void published(const CancelToken& token, const std::optional<Location>& previous = std::nullopt);
    // Worker-only retirement preserves displaced versions when a complete history cannot be captured.
    void preserveInactive() { m_retain |= m_hidden || m_previousStored; }
    // Leaves the private folder in place for the user, whatever it holds.
    void preserveAll() { m_retain = true; }

    const Location& destination() const { return m_destination; }
    const Location& anchor() const { return m_anchor.location(); }
    // Where a Move took the item from.
    const std::optional<Location>& origin() const { return m_origin; }
    const std::shared_ptr<const ProviderCopyEffect>& mergeOwner() const { return m_mergeOwner; }
    bool isPublished() const { return m_published; }
    bool replacing() const { return m_previous.has_value(); }
    bool storedLocally() const { return m_local.has_value(); }
    bool mergeSource() const { return m_mergeDestination.has_value(); }
    bool movedAway() const { return m_origin && m_originRemoved && !m_atOrigin; }
    // Whether the item is in private storage instead of at its destination.
    bool hidden() const { return m_hidden; }
    Location current() const;
    Location expectedLocation(bool undone) const;
    std::string inspectionPaths() const;
    bool usesMount(const HistoryMount& mount) const;

    // Throws unless every recorded version and folder is exactly as this effect left it.
    void validate(const CancelToken& token) const;
    // Whether validate() passes within a short deadline of its own.
    bool confirmUnchanged() const;
    // Undoes or redoes the item. `changed` is set as soon as anything on disk did.
    void reverse(const CancelToken& token, TransferResult& result, bool& changed);

    static bool cleanupPending();
    static std::vector<FileError> takeCleanupErrors();

  private:
    ProviderCopyEffect(
        Location destination, const Location& storageParent, provider_history::Tree tree,
        std::optional<provider_history::Tree> previous, std::vector<provider_history::DirectoryProof> parents
    );
    static std::shared_ptr<ProviderCopyEffect> prepareWithStorage(
        const Location& destination, const Location& staged, provider_history::Budget& budget, const CancelToken& token,
        bool replacement, const std::optional<Location>& historyRoot, bool local
    );
    // Marks the other folder of a Move for the lifetime of its history.
    void bindPeer(const Location& parent, const CancelToken& token);
    void validatePeerGuard(const CancelToken& token) const;
    void cleanupPeerGuard(const CancelToken& token) const;
    void validateParents(const CancelToken& token) const;
    void validateOriginParents(const CancelToken& token) const;
    void validateMove(const CancelToken& token) const;
    void validateLocal(const CancelToken& token) const;
    void reverseServer(const CancelToken& token, TransferResult& result, bool& changed);
    void reverseMove(const CancelToken& token, TransferResult& result, bool& changed);
    void reverseLocal(const CancelToken& token, TransferResult& result, bool& changed);
    std::vector<std::string> storageNames() const;
    void cleanup() const;

    Location m_destination;
    ProviderMarkerFolder m_anchor;
    provider_history::Tree m_tree;
    std::vector<provider_history::DirectoryProof> m_parents, m_originParents, m_mergeParents;
    std::optional<Location> m_mergeDestination;
    std::shared_ptr<const ProviderCopyEffect> m_mergeOwner;
    std::optional<Location> m_origin;
    std::optional<ProviderMarkerFolder> m_peer;
    std::optional<provider_history::Tree> m_original;
    bool m_originRemoved = false, m_atOrigin = false;
    std::optional<provider_history::Tree> m_previous;
    bool m_previousStored = false;
    std::optional<ProviderLocalCopies> m_local;
    bool m_published = false, m_hidden = false, m_retain = false;
  };
} // namespace luciole
