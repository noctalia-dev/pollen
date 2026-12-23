#pragma once

#include "features/apps/associations.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>

class Renderer;

namespace pollen::apps {
  struct IconContext {
    std::string theme;
    float bufferScale = 1;
    std::function<void()> loaded; // The image arrived and needs a frame.
  };
  std::unique_ptr<Node> appIcon(const Application& app, float size, Renderer& renderer, IconContext context);
} // namespace pollen::apps
