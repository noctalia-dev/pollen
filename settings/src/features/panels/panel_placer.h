#pragma once

#include "app/page_host.h"

#include <cstddef>

class Flex;

namespace pollen {
  class PanelScreen;
  class SettingControls;

  // Picks where each panel opens on a picture of the screen.
  class PanelPlacer {
  public:
    PanelPlacer(PageHost page, SettingControls& controls);
    void add(Flex& content);
    // Moves the pictured panels to match the current settings.
    void redraw();
    // The page that holds the picture is about to go away.
    void forget() { m_screen = nullptr; }

  private:
    PageHost m_page;
    SettingControls& m_controls;
    std::size_t m_panel = 0;
    PanelScreen* m_screen = nullptr;
  };
} // namespace pollen
