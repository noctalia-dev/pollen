#pragma once

#include "core/timer_manager.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

class Box;
class Button;
class InputArea;
class Renderer;
class Segmented;
struct KeyboardEvent;
struct LayoutRect;

namespace calc {
  class Keypad {
  public:
    static std::string valueFor(const KeyboardEvent& event, std::string_view decimal);
    void build(Box& root, std::string_view decimal, const std::function<void(const std::string&)>& press);
    void arrange(Renderer& renderer, const LayoutRect& area, bool visible, Segmented* angles, int base);
    void highlight(const KeyboardEvent& event, std::string_view value, const InputArea* focus);
    void release();

  private:
    struct Key {
      std::string value;
      Button* button;
      float fontSize = 0;
      std::vector<std::uint32_t> held;
      Timer release;
    };
    void setSecond(bool second);
    std::vector<Key> m_keys;
    bool m_second = false;
  };
} // namespace calc
