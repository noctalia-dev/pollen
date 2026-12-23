#pragma once

#include "core/timer_manager.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class ClipboardHistory;

// Narrows the history to the entries whose title contains the typed text, and maps what the list shows back to
// the history.
class ClipboardFilter {
public:
  // `queryChanged` runs once typing pauses, with the matches already updated.
  ClipboardFilter(const ClipboardHistory& history, std::function<void()> queryChanged);

  void setText(const std::string& text);
  // Drops the query and the matches.
  void reset();
  // Matches again after the history changed.
  void refresh();

  // Positions in the history, in its order.
  [[nodiscard]] const std::vector<std::size_t>& indices() const noexcept { return m_indices; }
  // Position among the matches, or the first one when the entry is not among them.
  [[nodiscard]] std::size_t positionOf(std::string_view storageId) const;

private:
  const ClipboardHistory& m_history;
  std::function<void()> m_queryChanged;
  std::vector<std::size_t> m_indices;
  std::string m_query;
  std::string m_pendingQuery;
  Timer m_debounceTimer;
};
