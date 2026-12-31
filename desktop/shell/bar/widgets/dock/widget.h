#pragma once

#include "icons/app_icon_state.h"
#include "render/animation/animation_manager.h"
#include "shell/bar/widget.h"
#include "shell/bar/widgets/dock/actions.h"
#include "shell/bar/widgets/dock/art.h"
#include "shell/bar/widgets/dock/group_header.h"
#include "shell/bar/widgets/dock/model.h"
#include "shell/bar/widgets/dock/pin_drag.h"
#include "shell/bar/widgets/dock/previews.h"

class Glyph;

class DockWidget final : public Widget {
public:
  DockWidget(
      umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, wl_output* output,
      DockWidgetOptions options, std::string position
  );
  ~DockWidget() override;
  void create() override;
  bool wantsBarHoverHighlight() const noexcept override { return false; }
  bool onPointerEvent(const PointerEvent& event) override {
    return m_previews.onPointerEvent(event) || m_actions.onPointerEvent(event);
  }
  bool canShrinkInLane() const noexcept override { return true; }
  bool constrainMain(Renderer& renderer, float available) override;
  int inwardOutset(const BarConfig& bar) const noexcept override;
  void appendOverflowInput(std::vector<InputRect>& rects) const override;
  void appendMinimizeTargets(MinimizeTargets& targets) const override;
  bool needsFrameTick() const override { return m_drag.dragging() && m_edgeSpeed != 0; }
  void onFrameTick(float deltaMs) override;
  void cycleAdjacent(int direction);

private:
  struct Entry {
    InputArea* area = nullptr;
    std::string key;
    std::optional<shell::dock::SpanState> from;
  };
  struct Item : Entry {
    Box* hover = nullptr;
    Node* icon = nullptr;
    Label* title = nullptr;
    Box* mark = nullptr;
  };
  struct WorkspaceGroup : Entry {
    wl_output* output = nullptr;
    Box* box = nullptr;
    Box* hover = nullptr;
    Node* dots = nullptr;
    shell::dock::GroupHeader header;
  };
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  void build(Renderer& renderer, bool animate);
  void transition(std::vector<Item>& items, std::vector<WorkspaceGroup>& groups, Node* strip);
  void addTile(Renderer& renderer, std::size_t index);
  void addGroup(std::size_t index);
  void updateState();
  void place(Node* node, float main, float cross) const;
  void size(auto* node, float main, float cross) const;
  void arrange(Renderer& renderer, float available);
  void scroll(float offset);
  void revealActive();
  void activateWorkspace(std::size_t index);
  bool canMagnify() const;
  void point(std::size_t index, float localX, float localY);
  void moveDrag(float main);
  bool applyTransforms(const SpringStep& step);
  void animateLens();
  void resetLens();
  std::string tooltip(std::size_t index) const;
  shell::dock::Metrics measureDock(float thickness, float fraction) const;

  umbriel::DesktopState& m_platform;
  WaylandConnection& m_wayland;
  ConfigService& m_config;
  wl_output* m_output;
  DockWidgetOptions m_options;
  std::string m_position;
  bool m_vertical;
  bool m_reverse;
  shell::dock::DockModel m_model;
  shell::dock::Actions m_actions;
  shell::dock::Previews m_previews;
  shell::dock::Art m_art;
  shell::dock::PinDrag m_drag;
  AppIconState m_iconState;
  Signal<>::ScopedConnection m_tintConnection;
  Node* m_view = nullptr;
  Node* m_strip = nullptr;
  Node* m_exits = nullptr;
  float m_progress = 1.F;
  float m_fromExtent = 0.F;
  Box* m_separator = nullptr;
  InputArea* m_prev = nullptr;
  InputArea* m_next = nullptr;
  InputArea* m_more = nullptr;
  std::vector<Item> m_items;
  std::vector<WorkspaceGroup> m_groups;
  std::vector<shell::dock::LensItem> m_lens;
  shell::dock::Metrics m_size{};
  shell::dock::Viewport m_viewport{};
  float m_offset = 0;
  float m_density = 0;
  std::uint64_t m_textGeneration = 0;
  bool m_rebuild = true;
  bool m_reveal = true;
  AnimationManager::Id m_lensAnimId = 0;
  std::optional<std::size_t> m_hover;
  float m_pointer = 0;
  float m_edgeSpeed = 0;
};
