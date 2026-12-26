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

namespace pollen::desktop::recovery {

  enum class Choice { Waiting, Restart, Dismiss };

  class Dialog {
  public:
    explicit Dialog(WaylandConnection& connection);
    ~Dialog();
    [[nodiscard]] Choice choice() const { return m_choice; }

  private:
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);

    WaylandConnection& m_connection;
    GlSharedContext m_shared;
    RenderContext m_render;
    AnimationManager m_animations;
    std::unique_ptr<Flex> m_root;
    InputDispatcher m_input;
    LayerSurface m_surface;
    InputArea* m_restart = nullptr;
    Choice m_choice = Choice::Waiting;
  };

} // namespace pollen::desktop::recovery
