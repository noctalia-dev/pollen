#pragma once

#include "icons/icon_resolver.h"
#include "render/animation/animation_manager.h"
#include "render/core/mat3.h"
#include "render/scene/input_dispatcher.h"
#include "shell/desktop/icons/desktop_icon_tile.h"
#include "shell/desktop/icons/desktop_icons.h"

#include <functional>

class Input;
class LayerSurface;
struct KeyboardEvent;

class DesktopGroupPanel {
public:
  explicit DesktopGroupPanel(DesktopIcons& owner);
  ~DesktopGroupPanel();

  enum class Mode { Browse, Rename };
  std::function<void(DesktopIconSelection, std::uint32_t)> onMenu;
  std::function<void()> onClosing;
  LayerSurface* surface() const { return m_surface.get(); }
  void open(DesktopIconSelection selection, Mode mode = Mode::Browse);
  void close();
  void requestRedraw();
  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);

private:
  struct Press {
    int index;
    float x;
    float y;
    Vec2 origin;
    float dx = 0;
    float dy = 0;
    bool dragging = false;
  };

  bool locked() const;
  void layout();
  int hit(float x, float y) const;
  Vec2 slotOrigin(int slot) const;
  void paint(bool animate = true);
  void slideTo(std::size_t index, Vec2 position);
  void openMember(int index);
  void memberMenu(int index, PopupAnchorRect anchor, std::uint32_t serial);
  void editName();
  void finishName(bool save);
  bool handleEditPointer(const PointerEvent& event, float x, float y);
  void drop(int index, float x, float y);
  int count() const { return static_cast<int>(m_files.size()); }

  DesktopIcons& m_owner;
  DesktopIconSelection m_selection{};
  std::vector<DesktopFile> m_files;
  IconResolver m_icons;
  AnimationManager m_animations;
  std::unique_ptr<Node> m_scene;
  std::unique_ptr<LayerSurface> m_surface;
  std::vector<desktop_icon::Tile> m_tiles;
  struct Slide {
    SpringState x;
    SpringState y;
  };
  std::vector<Slide> m_slides;
  Box* m_card = nullptr;
  Box* m_edit = nullptr;
  Label* m_title = nullptr;
  Input* m_field = nullptr;
  InputDispatcher m_input;
  Mode m_mode = Mode::Browse;
  std::optional<Press> m_press;
  int m_hover = -1;
  int m_focus = -1;
  int m_columns = 1;
  int m_rows = 1;
  int m_row = 0;
  float m_cellWidth = 0;
  float m_cellHeight = 0;
  float m_scroll = 0;
};
