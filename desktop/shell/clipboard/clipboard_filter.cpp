#include "shell/clipboard/clipboard_filter.h"

#include "shell/clipboard/clipboard_entry_text.h"
#include "shell/clipboard/clipboard_history.h"
#include "util/string_utils.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace {

  constexpr auto kDebounceInterval = std::chrono::milliseconds(120);

} // namespace

ClipboardFilter::ClipboardFilter(const ClipboardHistory& history, std::function<void()> queryChanged)
    : m_history(history), m_queryChanged(std::move(queryChanged)) {}

void ClipboardFilter::setText(const std::string& text) {
  if (text == m_pendingQuery && text == m_query) {
    return;
  }
  m_pendingQuery = text;

  m_debounceTimer.start(kDebounceInterval, [this] {
    if (m_pendingQuery == m_query) {
      return;
    }
    m_query = m_pendingQuery;
    refresh();
    m_queryChanged();
  });
}

void ClipboardFilter::reset() {
  m_debounceTimer.stop();
  m_query.clear();
  m_pendingQuery.clear();
  m_indices.clear();
}

void ClipboardFilter::refresh() {
  m_indices.clear();
  const auto& entries = m_history.entries();

  // Case-insensitive substring match on the entry title.
  std::string needle = m_query;
  StringUtils::toLowerInPlace(needle);

  m_indices.reserve(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i) {
    if (!needle.empty()) {
      std::string title = clipboard_entry_text::title(entries[i]);
      StringUtils::toLowerInPlace(title);
      if (!title.contains(needle)) {
        continue;
      }
    }
    m_indices.push_back(i);
  }
}

std::size_t ClipboardFilter::positionOf(std::string_view storageId) const {
  const auto it = std::ranges::find_if(m_indices, [&](std::size_t index) {
    return m_history.entries()[index].storageId == storageId;
  });
  return it == m_indices.end() ? 0 : static_cast<std::size_t>(it - m_indices.begin());
}
