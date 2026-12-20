#pragma once

#include <functional>
#include <memory>

class Button;
class Flex;
class Renderer;

namespace screenshot::annotate {

  // Capture popover: the actions that discard the edit and capture something new.
  class CapturePanel {
  public:
    struct Actions {
      std::function<void()> captureRegion;
      std::function<void()> captureWindow;
    };

    [[nodiscard]] std::unique_ptr<Flex> build(Actions actions);
    void refresh(bool open, Renderer* renderer);
    void position(const Flex& toolbar, const Button* anchor, float surfaceWidth, float surfaceHeight);

  private:
    Flex* m_panel = nullptr;
  };

} // namespace screenshot::annotate
