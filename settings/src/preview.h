#pragma once

#include <memory>
#include <string_view>

class Box;
namespace pollen {
  class Model;
  // Draw a small, non-interactive desktop illustration using the same UI controls.
  // It reflects the mock model (never captures the real desktop).
  std::unique_ptr<Box> desktopPreview(const Model& model, std::string_view kind, float width, float height);
} // namespace pollen
