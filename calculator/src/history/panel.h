#pragma once

#include "history.h"

#include <functional>
#include <memory>

class Button;
class Flex;
class Label;
class Node;
class ScrollView;
class Toggle;

namespace calc {
  class HistoryPanel {
  public:
    HistoryPanel();
    std::unique_ptr<Flex> build(std::function<void(const std::string&)> recall);
    void record(Entry entry);
    void sync();
    void reveal(const Node* focused);

  private:
    History m_history;
    std::function<void(const std::string&)> m_recall;
    ScrollView* m_list = nullptr;
    Button* m_clear = nullptr;
    Flex* m_empty = nullptr;
    Toggle* m_remember = nullptr;
    Label* m_warning = nullptr;
    bool m_dirty = true;
  };
} // namespace calc
