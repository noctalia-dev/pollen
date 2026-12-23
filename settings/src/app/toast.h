#pragma once

#include "app/notice.h"
#include "core/timer_manager.h"

#include <functional>
#include <string>

class Flex;
class Node;
class Renderer;
class ScrollView;

namespace pollen {
  // Reports the outcome of an action for a few seconds.
  class Toast {
  public:
    // `changed` runs when the message appears or goes away and sync() has to follow.
    explicit Toast(std::function<void()> changed);

    // A message with `undo` offers it as a button and stays longer.
    void show(std::string message, Notice kind, std::function<void()> undo = {});
    void clear();
    bool offersUndo() const { return m_undo != nullptr; }

    // Call before the scene is destroyed. The next sync() builds the toast into the new one.
    void detach() { m_node = nullptr; }
    // Shows the message in the corner of the page, or over the dialog that scrolls `form`.
    void sync(Node& root, Renderer& renderer, float pageWidth, const ScrollView* form);

  private:
    std::function<void()> m_changed;
    std::string m_message;
    Notice m_kind = Notice::Info;
    std::function<void()> m_undo;
    Timer m_timer;
    Flex* m_node = nullptr;
  };
} // namespace pollen
