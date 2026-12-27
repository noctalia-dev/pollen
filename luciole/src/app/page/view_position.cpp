#include "app/page/view_position.h"

#include "ui/controls/scroll_view.h"
#include "ui/controls/virtual_grid_view.h"

#include <algorithm>
#include <utility>

void ViewPosition::capture(const VirtualGridView& list, const luciole::DirectoryModel& model) {
  const auto first = list.firstVisibleIndex();
  const auto& rows = model.rows();
  if (first && *first < rows.size()) {
    m_anchor = rows[*first];
    m_anchorOffset = std::min(0.0F, list.firstVisibleOffset());
  }
}

void ViewPosition::showStart() {
  m_anchor.reset();
  m_history.reset();
  m_toStart = true;
}

std::optional<float>
ViewPosition::apply(VirtualGridView& list, const luciole::DirectoryModel& model, float groupHeader) {
  if (std::exchange(m_toStart, false)) {
    // Preference notifications and view switches can capture another anchor after showStart().
    m_anchor.reset();
    m_history.reset();
    list.setSelectedIndex(list.selectedIndex(), false);
    list.scrollView().requestScrollToOffset(0);
  }
  const auto& rows = model.rows();
  if (const auto anchor = std::exchange(m_anchor, std::nullopt)) {
    if (const auto found = std::ranges::find(rows, *anchor); found != rows.end()) {
      const auto index = static_cast<std::size_t>(std::distance(rows.begin(), found));
      const bool startsGroup = m_anchorOffset == 0 && std::ranges::contains(model.groupStarts(), index);
      list.scrollToIndex(index, true, startsGroup ? -groupHeader : m_anchorOffset);
    }
  }
  const auto viewport = std::exchange(m_history, std::nullopt);
  if (!viewport) {
    return std::nullopt;
  }
  const auto found = viewport->first ? std::ranges::find(rows, *viewport->first) : rows.end();
  if (found != rows.end()) {
    list.scrollToIndex(static_cast<std::size_t>(found - rows.begin()), true, viewport->withinRow);
  } else {
    list.scrollView().requestScrollToOffset(viewport->vertical);
  }
  return viewport->horizontal;
}
