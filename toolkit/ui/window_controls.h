#pragma once

#include <string>

class Button;
class Flex;
class ToplevelSurface;

namespace ui {
  struct WindowControlLabels {
    std::string minimize;
    std::string maximize;
    std::string close;
  };

  // The host row owns the buttons. Sync after each configure, even when only capabilities changed.
  class WindowControls {
  public:
    void appendTo(Flex& row, ToplevelSurface& surface, WindowControlLabels labels);
    void sync(const ToplevelSurface& surface) const;

  private:
    Button* m_minimize = nullptr;
    Button* m_maximize = nullptr;
    Button* m_close = nullptr;
  };
} // namespace ui
