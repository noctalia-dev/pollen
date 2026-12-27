#pragma once

#include "browser/browser_controller.h"

#include <optional>

class VirtualGridView;

// Where the file list scrolls on the next layout: to the start of a new order, to the item that was first before the
// layout changed, or to where a visited folder was left.
class ViewPosition {
public:
  // Keeps the first visible item in view across the next layout change.
  void capture(const VirtualGridView& list, const luciole::DirectoryModel& model);
  void forgetAnchor() { m_anchor.reset(); }
  // Shows the beginning of a new order, whatever is captured before the layout.
  void showStart();
  void restore(const std::optional<luciole::BrowseViewport>& viewport) { m_history = viewport; }
  // Scrolls `list`; group rows leave room for a header of `groupHeader`. Returns a restored horizontal offset.
  std::optional<float> apply(VirtualGridView& list, const luciole::DirectoryModel& model, float groupHeader);

private:
  std::optional<luciole::EntryId> m_anchor;
  float m_anchorOffset = 0;
  bool m_toStart = false;
  std::optional<luciole::BrowseViewport> m_history;
};
