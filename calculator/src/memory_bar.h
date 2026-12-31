#pragma once

#include "engine.h"

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

class Box;
class Button;
class Label;
class Renderer;
struct LayoutRect;

namespace calc {
  class MemoryBar {
  public:
    void build(
        Box& root, Box& display, const std::function<void(MemoryAction)>& update,
        const std::function<void(const std::string&)>& recall
    );
    void arrange(Renderer& renderer, const LayoutRect& area, bool visible, bool hasPreview);
    float arrangeLabel(Renderer& renderer, const LayoutRect& area, std::string_view hint, float maxWidth);
    bool begin(MemoryAction action, bool hasPreview);
    std::optional<Problem> complete(Result result);

  private:
    Label* m_label = nullptr;
    std::vector<Button*> m_keys;
    Button* m_clear = nullptr;
    Button* m_recall = nullptr;
    std::optional<Answer> m_value;
    bool m_busy = false;
  };
} // namespace calc
