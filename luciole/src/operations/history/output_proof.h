#pragma once

#include "fs/cancel_token.h"
#include "fs/location.h"
#include "operations/history/provider_copy_proof.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <variant>
#include <vector>

namespace luciole {
  class HistoryRevisions;
  namespace transfer {
    struct Tree;
  }
  // What an item published by a job, and everything in it, must still look like before history touches it.
  struct OutputProof {
    std::string name;
    std::variant<struct stat, provider_history::Tree> facts;
    std::vector<OutputProof> children;
    // False for a folder recorded without its entries.
    bool recursive = true;

    // Counts every entry against `remaining`.
    static OutputProof capture(
        int parent, const std::string& name, std::size_t& remaining, const CancelToken& token, bool recursive = true
    );
    static OutputProof capture(const Location& location, provider_history::Budget& budget, const CancelToken& token);

    bool directory() const;
    // Lets `revisions` follow the files as the job itself renames and unlinks them.
    void remember(HistoryRevisions& revisions) const;
    // Throws unless the item at `location` matches, and passes `matches` where one is given.
    void verify(
        const Location& location, const CancelToken& token, const HistoryRevisions& revisions,
        const std::function<bool(transfer::Tree&)>& matches = {}
    ) const;
    // Deletes the item, stopping at the first entry that does not match.
    void remove(
        const Location& location, const CancelToken& token, const std::shared_ptr<HistoryRevisions>& revisions
    ) const;
    // Accepts the folder's new size and times after the job changed its entries. Anything else changed throws.
    void refreshFolder(const Location& location, const CancelToken& token);
  };
} // namespace luciole
