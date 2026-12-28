#pragma once

#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <string>

class Button;
class Image;
class Input;
class Renderer;
class ToplevelSurface;

namespace pollen {
  class Navigation;

  struct HeaderHost {
    const Navigation& navigation;
    ToplevelSurface& surface;
    std::function<void()> back;
    std::function<void()> forward;
    std::function<void(const std::string&)> search;
    // Opens the best match.
    std::function<void(const std::string&)> submitSearch;
    std::function<bool()> canChooseTheme;
    std::function<void(bool light)> chooseTheme;
  };

  // The top of the window: title, history arrows, search, theme switch and, without a title bar, the window buttons.
  class Header {
  public:
    static constexpr float kHeight = 66;

    explicit Header(HeaderHost host);

    // `rail` is the width of the sidebar below.
    std::unique_ptr<Node> build(Renderer& renderer, float width, float rail);
    // Call before the scene is destroyed.
    void detach();
    void setCanGoBack(bool enabled);
    Input* search() const { return m_search; }
    void clearSearch();

    // The logo follows the palette, so it is drawn again after a change.
    void invalidateLogo() { m_logoDirty = true; }
    void sync(Renderer& renderer, float bufferScale);

  private:
    HeaderHost m_host;
    Input* m_search = nullptr;
    Button* m_backButton = nullptr;
    Button* m_minimize = nullptr;
    Button* m_maximize = nullptr;
    Button* m_close = nullptr;
    Image* m_logo = nullptr;
    bool m_logoDirty = true;
  };
} // namespace pollen
