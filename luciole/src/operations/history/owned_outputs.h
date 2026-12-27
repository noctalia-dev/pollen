#pragma once

#include "operations/history/output_proof.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace luciole {
  // Whether `location` is `parent` itself or lies below it.
  bool atOrBelow(const Location& location, const Location& parent);

  // The items one job has on disk, each with the proof that history checks before touching it. No item lies inside
  // another: publishing into an owned folder changes that folder's proof instead.
  class OwnedOutputs {
  public:
    struct Item {
      Location location;
      OutputProof proof;
    };
    OwnedOutputs(CancelToken token, std::shared_ptr<HistoryRevisions> revisions)
        : m_token(std::move(token)), m_revisions(std::move(revisions)) {}

    const std::vector<Item>& items() const { return m_items; }
    void assign(std::vector<Item> items) { m_items = std::move(items); }
    void clear() { m_items.clear(); }
    // The item at `location` or around it.
    const Item* owner(const Location& location) const;
    // The recorded entry at `location`, also inside an item.
    OutputProof* proofAt(const Location& location);
    // Verifies the item at or around `location`. A folder recorded without its entries gets them recorded when
    // `location` is inside it, counted against `remaining`.
    void checkOwner(const Location& location, std::size_t& remaining);
    // Records that the job put something at `location`, or removed what was there.
    void edit(const Location& location, std::optional<OutputProof> value);
    // Edited folders can change again on disk after edit(), as staging in them is cleaned up. Records them as they are.
    void refreshEdited();
    void verify(const CancelToken& token) const;

  private:
    std::vector<Item> m_items;
    std::set<std::string> m_editedFolders;
    CancelToken m_token;
    std::shared_ptr<HistoryRevisions> m_revisions;
  };
} // namespace luciole
