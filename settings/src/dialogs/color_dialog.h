#pragma once

#include "render/core/color.h"
#include "render/scene/input_dispatcher.h"

#include <functional>
#include <optional>
#include <string>

class Box;
class Node;
class Renderer;
struct KeyboardEvent;

namespace pollen {
  struct ColorRequest {
    std::string title;
    Color color;
    bool alpha = false;
    std::function<void(const Color&)> apply;
  };

  struct ColorDialogHost {
    InputDispatcher& dispatcher;
    std::function<void()> closeDropdown;
    std::function<void()> requestLayout;
  };

  // Picks one color. Opens above the page or above another dialog.
  class ColorDialog {
  public:
    explicit ColorDialog(ColorDialogHost host);

    void open(ColorRequest request);
    bool isOpen() const { return m_request.has_value(); }

    // Call before the scene is destroyed. The next sync() builds the dialog into the new one.
    void detach();
    void sync(Node& root, Renderer& renderer);
    // Returns true when the dialog used the key press.
    bool keyPressed(const KeyboardEvent& event);

  private:
    void close();
    void apply();

    ColorDialogHost m_host;
    std::optional<ColorRequest> m_request;
    Box* m_overlay = nullptr;
    InputDispatcher::TabFocusSnapshot m_previousFocus;
    bool m_dirty = false;
  };
} // namespace pollen
