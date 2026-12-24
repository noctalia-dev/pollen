#pragma once

#include <functional>
#include <memory>
#include <string>

class Input;
class Node;
class Renderer;

namespace pollen::cursors {
  std::unique_ptr<Node> picker(
      Renderer& renderer, std::unique_ptr<Input> custom, float width, std::function<void()> layout,
      std::function<void(const std::string&)> apply
  );
} // namespace pollen::cursors
