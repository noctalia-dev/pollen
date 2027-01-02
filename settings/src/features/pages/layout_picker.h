#pragma once

#include "app/page_host.h"

#include <string>
#include <utility>
#include <vector>

class Flex;
class Node;

namespace pollen {
  class SettingControls;

  // Illustrated choices for the window layout.
  class LayoutPicker {
  public:
    LayoutPicker(PageHost page, SettingControls& controls);
    void add(Flex& content, float width);
    // Draws the illustrations again with the current settings.
    void redraw();
    // The page that holds the illustrations is about to go away.
    void forget() { m_previews.clear(); }

  private:
    PageHost m_page;
    SettingControls& m_controls;
    std::vector<std::pair<Node*, std::string>> m_previews;
  };
} // namespace pollen
