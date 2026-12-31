#pragma once

#include "format.h"

#include <functional>
#include <optional>

class Box;
class Segmented;
class Renderer;
class Label;
namespace ui {
  class ActionItem;
}

namespace calc::programmer {
  class Panel {
  public:
    void build(Box& root, Box& display, const std::function<void(Format)>& change);
    // Returns the height occupied by the format controls above the display.
    float arrange(Renderer& renderer, bool visible, float toolbarY, float width, float height);
    void show(std::optional<Word> value, std::string_view status);
    Format format;

  private:
    struct Row {
      ui::ActionItem* item = nullptr;
      Label* value = nullptr;
      std::string text;
    };
    std::array<Row, bases.size()> m_rows;
    Segmented* m_widths = nullptr;
    Segmented* m_sign = nullptr;
  };
} // namespace calc::programmer
