#pragma once

#include "operations/history/move_receipt.h"

#include <cstddef>
#include <memory>
#include <vector>

// The effects of one native Move job, in the order they ran, where an effect changes what an earlier or later one
// recorded. An item moved into an already moved folder changes that folder's proof. A folder that is replaced after the
// job moved items into it needs a full sequence: its contents, and the folders around every item, depend on which
// effects have run, so history keeps them in order and checks each against that point.
namespace luciole::move_sequence {
  using Effects = std::vector<std::shared_ptr<const MoveEffect>>;
  // Brings the recorded contents of moved folders up to date with the later effects and `copies` inside them. Folders
  // that are complete already are left alone unless `refresh` is set or there are copies.
  Effects compose(
      const Effects& effects, bool refresh, const CancelToken& token,
      const std::vector<std::shared_ptr<const CopyEffect>>& copies = {}
  );
  // Whether a displaced folder held items the job had moved there.
  bool needed(const Effects& effects, const CancelToken& token);
  // Records the contents of folders at or below `destination` before the job displaces it.
  Effects checkpoint(
      const Effects& effects, const Location& destination, std::size_t& remaining, const CancelToken& token,
      const std::vector<std::shared_ptr<const MoveFolder>>& folders
  );
  // Works out what every displaced folder held before the job.
  Effects prepare(const Effects& effects, const CancelToken& token);
  // `effect` as it is about to replay, with the current contents of the item it displaced.
  std::shared_ptr<const MoveEffect>
  replayed(const std::shared_ptr<const MoveEffect>& effect, HistoryRevisions& revisions, const CancelToken& token);
  // Throws unless a prepared sequence can replay. `folderParents` holds the retained merge containers.
  void validate(
      const Effects& effects, const MoveParents& folderParents, bool undone, HistoryRevisions& revisions,
      const CancelToken& token
  );
} // namespace luciole::move_sequence
