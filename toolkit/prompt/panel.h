#pragma once

#include "render/animation/animation_manager.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/flex.h"
#include "wayland/layer_surface.h"

#include <memory>

class WaylandConnection;
struct PointerEvent;
struct KeyboardEvent;

namespace pollen::prompt {
  // A standalone prompt must still work when the desktop process is unavailable.
  class Panel {
  public:
    Panel(WaylandConnection& connection, LayerSurfaceConfig config, float textSize);
    virtual ~Panel();

  protected:
    void show(std::unique_ptr<Flex> root, InputArea* focus, std::uint32_t fitWidth = 0);
    virtual void keyboard(const KeyboardEvent& event);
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
} // namespace pollen::prompt
