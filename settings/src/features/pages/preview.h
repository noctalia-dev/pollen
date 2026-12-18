#pragma once

#include <memory>
#include <string_view>

class Box;
class Renderer;

namespace pollen {
  class Model;
  struct Domain;
  std::unique_ptr<Box> categoryBanner(Renderer& renderer, const Domain& domain, float width);
  std::unique_ptr<Box> layoutPreview(const Model& model, std::string_view mode, float width, float height);
} // namespace pollen
