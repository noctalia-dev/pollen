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
  std::unique_ptr<Node> appIcon(const Application& app, float size, Renderer& renderer, const IconContext& context);
  std::unique_ptr<Node> iconThemePreview(Renderer& renderer, std::string theme, std::function<void()> loaded);
} // namespace pollen::apps
