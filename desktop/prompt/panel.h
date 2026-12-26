#pragma once

#include "render/animation/animation_manager.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "render/scene/input_dispatcher.h"
#include "shell/wayland/layer_surface.h"
#include "ui/controls/flex.h"

#include <memory>

class WaylandConnection;
struct PointerEvent;
struct KeyboardEvent;

namespace pollen::desktop::prompt {
  // A standalone prompt must still work when the desktop process is unavailable.
  class Panel {
  public:
    Panel(WaylandConnection& connection, LayerSurfaceConfig config);
    virtual ~Panel();

  protected:
    void show(std::unique_ptr<Flex> root, InputArea* focus, std::uint32_t fitWidth = 0);
    virtual void keyboard(const KeyboardEvent& event) = 0;
    virtual void close() = 0;

    WaylandConnection& m_connection;
    InputDispatcher m_input;
    Renderer& initialRenderer() { return m_initialRenderer; }
    LayerSurface& surface() { return m_surface; }

  private:
    void pointer(const PointerEvent& event);
    GlSharedContext m_shared;
    RenderContext m_render;
    ScaledRenderer m_initialRenderer{m_render, 1.F};
    AnimationManager m_animations;
    std::unique_ptr<Flex> m_root;
    LayerSurface m_surface;
  };
} // namespace pollen::desktop::prompt
