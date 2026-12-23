#pragma once

#include "render/core/color.h"
#include "render/scene/input_dispatcher.h"

#include <functional>
#include <optional>
#include <string>
#include <variant>

class Box;
class Button;
class Flex;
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

  struct GlyphRequest {
    std::string title;
    std::string glyph;
    std::function<void(const std::string&)> apply;
  };

  struct PickerDialogHost {
    InputDispatcher& dispatcher;
    std::function<void()> closeDropdown;
    std::function<void()> requestLayout;
  };

  // Picks one color or glyph. Opens above the page or above another dialog.
  class PickerDialog {
  public:
    using Request = std::variant<ColorRequest, GlyphRequest>;

    explicit PickerDialog(PickerDialogHost host);

    void open(Request request);
    bool isOpen() const { return m_request.has_value(); }

    // Call before the scene is destroyed. The next sync() builds the dialog into the new one.
    void detach();
    void sync(Node& root, Renderer& renderer);
    // Returns true when the dialog used the key press.
    bool keyPressed(const KeyboardEvent& event);

  private:
    void close();
    void apply();
    // Each returns the area to focus first.
    InputArea* addPicker(Flex& content, float width, ColorRequest& request);
    InputArea* addPicker(Flex& content, GlyphRequest& request);

    PickerDialogHost m_host;
    std::optional<Request> m_request;
    Box* m_overlay = nullptr;
    Button* m_apply = nullptr;
    InputDispatcher::TabFocusSnapshot m_previousFocus;
    bool m_dirty = false;
  };
} // namespace pollen
