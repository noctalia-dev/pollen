#pragma once

#include "core/timer_manager.h"

#include <functional>

class Flex;
class InputArea;
class Node;
class Renderer;

namespace pollen {
  // The hint of the control under the pointer, or of the focused one during keyboard use.
  class Tooltip {
  public:
    explicit Tooltip(std::function<void()> requestLayout);

    // Hides the current hint and shows the one of `area` after a moment.
    void schedule(const InputArea* area);

    // Call before the scene is destroyed. The next sync() builds the hint into the new one.
    void detach() { m_node = nullptr; }
    // `area` is the control that shows a hint now, null for none.
    void sync(Node& root, Renderer& renderer, const InputArea* area);

  private:
    std::function<void()> m_requestLayout;
    Timer m_timer;
    bool m_ready = false;
    Flex* m_node = nullptr;
  };
} // namespace pollen
