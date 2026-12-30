#pragma once

#include <cstdint>
#include <functional>
#include <optional>

class Box;
class Renderer;
class Segmented;
struct LayoutRect;
class InputArea;

namespace calc {
  enum class Mode { Basic, Scientific, Programmer };

  class ModePicker {
  public:
    static std::optional<Mode> shortcut(std::uint32_t sym);
    void build(Box& root, const std::function<void(Mode)>& choose);
    void arrange(Renderer& renderer, Mode mode, const LayoutRect& rect);
    InputArea* focusArea() const;
    const InputArea* hintFor(const InputArea* area) const;

  private:
    Segmented* m_tabs = nullptr;
  };
} // namespace calc
