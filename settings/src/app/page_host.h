#pragma once

#include "app/navigation.h"

#include <functional>
#include <string>

class Node;
class Renderer;

namespace pollen {
  class ConfigSync;
  class Dialogs;
  class Model;
  class Toast;

  // The page being built.
  struct PageLayout {
    float width = 0;
    Node* highlight = nullptr; // Scrolled into view once the page is built.
  };

  // What the parts of a page share.
  struct PageHost {
    Model& model;
    ConfigSync& config;
    Navigation& navigation;
    Dialogs& dialogs;
    Toast& toast;
    PageLayout& layout;
    std::function<Renderer&()> renderer;
    std::function<void()> requestLayout;
    // Builds the page again, at the same scroll position and focus with `keepScroll`.
    std::function<void(bool keepScroll)> requestBody;
    // False while building the page again would disturb an edit in progress.
    std::function<bool()> canRefresh;
    // Updates which actions, such as reset, apply to the current values.
    std::function<void()> refreshActions;
    std::function<void(Location location, std::string highlight)> navigate;
  };
} // namespace pollen
