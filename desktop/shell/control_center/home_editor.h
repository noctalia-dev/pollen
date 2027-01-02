#pragma once

#include "shell/control_center/home_controls.h"
#include "shell/controls/reorder.h"
#include "ui/controls/scroll_view.h"

class HomeTab;

namespace control_center {
  // Each output has its own live Home and scroll positions. All outputs edit the same draft.
  class HomeEditor {
  public:
    HomeEditor(std::unique_ptr<HomeTab> home, ControlCenterConfig& draft, wl_output* output);
    ~HomeEditor();
    void mount(Node& scene, InputDispatcher::CursorShapeCallback cursor, const Config& config, float top, float bottom);
    void unmount();
    void layout(Renderer& renderer);
    bool scrollOnDrag(float x, float y, float deltaMs);
    bool onPointerEvent(const PointerEvent& event);
    bool active() const { return m_overlay && m_overlay->active(); }

  private:
    std::unique_ptr<Flex> picker(float width, float height);
    void syncGeometry();
    void addColumn(std::size_t lane);
    bool accepts(shell::reorder::Move move) const;
    bool apply(shell::reorder::Move move);

    std::unique_ptr<HomeTab> m_home;
    HomePreview m_preview;
    std::array<ScrollViewState, 3> m_scroll;
    std::vector<std::string> m_choices;
    std::vector<shell::reorder::Item> m_items;
    std::vector<shell::reorder::Target> m_targets;
    std::unique_ptr<shell::reorder::Overlay> m_overlay;
    Node* m_dragLayer = nullptr;
    ScrollView* m_picker = nullptr;
    Flex* m_remove = nullptr;
    LayoutSize m_size;
    float m_scale = 1.F;
    bool m_scrolled = false;
  };
} // namespace control_center
