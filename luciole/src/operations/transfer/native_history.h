#pragma once

#include "fs/cancel_token.h"
#include "fs/location.h"
#include "fs/posix_fd.h"
#include "fs/transfer_types.h"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <vector>

// Collects the proofs that Undo of a native job needs, through the hooks of its transfer::Work. History is optional:
// when a proof cannot be made, collection stops and the transfer goes on. Prepared proofs keep displaced data alive, so
// these objects must outlive the run, and preserve() must run when a job that displaced data ends without a receipt.
namespace luciole {
  class CopiedMoveEffect;
  class CopyEffect;
  class CopyReceipt;
  class HistoryRevisions;
  class MoveEffect;
  class MoveFolder;
  class MoveReceipt;
  struct MoveHistoryRoot;
  namespace transfer {
    struct Source;
    struct Work;
  } // namespace transfer

  class NativeMoveHistory {
  public:
    // Collects at most `limit` effects. `sources` must outlive this object.
    NativeMoveHistory(
        std::size_t limit, CancelToken token, std::shared_ptr<HistoryRevisions> revisions, Location destination,
        const std::vector<Location>& sources
    );
    NativeMoveHistory(const NativeMoveHistory&) = delete;
    NativeMoveHistory& operator=(const NativeMoveHistory&) = delete;
    // `copied` also covers items that a copy and removal moves to another filesystem.
    void attach(transfer::Work& work, bool copied);
    // The receipt of a completed job that moved `items` and merged `merged` folders, if every one has its proof.
    std::shared_ptr<const MoveReceipt> capture(std::size_t items, std::size_t merged);
    // Whether the proofs no longer matched the files.
    bool captureFailed() const { return m_captureFailed; }
    // Leaves displaced data in place and names it in the results.
    void preserve(std::vector<TransferResult>& outcomes) const;

  private:
    template <typename T> struct Recorded {
      std::shared_ptr<const T> effect;
      std::size_t source;
    };
    bool room() const { return m_moves.size() + m_prepared.size() + m_folders.size() + m_copied.size() < m_limit; }
    std::shared_ptr<const MoveHistoryRoot> sourceRetention(const transfer::Source& source);
    std::shared_ptr<const MoveHistoryRoot> retention(const Location& folder, int parent);
    std::shared_ptr<const MoveEffect> contents(std::shared_ptr<const MoveEffect> effect);

    std::size_t m_limit, m_remaining = 16384;
    bool m_collecting, m_captureFailed = false;
    CancelToken m_token;
    std::shared_ptr<HistoryRevisions> m_revisions;
    Location m_destination;
    std::shared_ptr<const MoveHistoryRoot> m_root;
    const std::vector<Location>& m_sources;
    std::map<std::size_t, std::shared_ptr<const MoveHistoryRoot>> m_sourceRoots;
    std::vector<std::shared_ptr<const MoveEffect>> m_moves;
    std::vector<Recorded<MoveEffect>> m_prepared;
    std::vector<Recorded<MoveFolder>> m_folders;
    std::vector<Recorded<CopiedMoveEffect>> m_copied;
  };

  // The same for copies and links.
  class NativeCopyHistory {
  public:
    // `destination` is native unless `limit` is zero.
    NativeCopyHistory(
        std::size_t limit, CancelToken token, std::shared_ptr<HistoryRevisions> revisions, Location destination,
        TransferAction action
    );
    NativeCopyHistory(const NativeCopyHistory&) = delete;
    NativeCopyHistory& operator=(const NativeCopyHistory&) = delete;
    void attach(transfer::Work& work);
    // The receipt of a completed job that copied `items`, if every one has its proof.
    std::shared_ptr<const CopyReceipt> capture(std::optional<std::size_t> items);
    bool captureFailed() const { return m_captureFailed; }
    void preserve(std::vector<TransferResult>& outcomes) const;

  private:
    struct Prepared {
      std::shared_ptr<const CopyEffect> effect;
      std::size_t source;
    };
    std::size_t m_limit, m_remaining = 16384;
    bool m_collecting, m_captureFailed = false;
    CancelToken m_token;
    std::shared_ptr<HistoryRevisions> m_revisions;
    Location m_destination;
    TransferAction m_action;
    // Opened for the first copy. Displaced items are kept beside the destination's other entries.
    Fd m_retentionParent;
    std::vector<std::shared_ptr<const CopyEffect>> m_copies;
    std::size_t m_published = 0;
    // Keep displaced data alive until every source has finished, even if optional history is disqualified.
    std::vector<Prepared> m_prepared;
  };
} // namespace luciole
