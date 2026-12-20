#pragma once

#include <functional>
#include <memory>

class Button;
class Flex;
class Label;
class Renderer;

namespace screenshot::annotate {

  // Zoom popover: the stepper and fit button for the display-only view transform.
  class ZoomPanel {
  public:
    struct Actions {
      std::function<void()> zoomOut;
      std::function<void()> zoomIn;
      std::function<void()> reset;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(Actions actions);
    void refresh(double zoom, bool open, Renderer* renderer);
    void position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  private:
    Flex* m_panel = nullptr;
    Label* m_label = nullptr;
  };

} // namespace screenshot::annotate
