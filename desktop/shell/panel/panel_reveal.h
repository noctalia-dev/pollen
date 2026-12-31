#pragma once

#include "render/animation/animation_manager.h"
#include "render/scene/node.h"
#include "shell/panel/attached_panel_context.h"
#include "shell/panel/panel_bar_hooks.h"

#include <functional>
#include <optional>

class ConfigService;
class LayerSurface;
class Panel;

// How far the open panel has grown out of its edge, or faded in when it floats, and the material that shows it.
class PanelReveal {
public:
  struct Frame {
    Node& root;
    LayerSurface& surface;
    const Panel& panel;
    const ConfigService& config;
    LayoutRect card;
    float backgroundOpacity = 1.0F;
    // Set once the bar the panel is joined to stands still; the compositor then joins both surfaces.
    const LayerSurface* settledHost = nullptr;
    // Another panel is still joined to the host, and the compositor joins only one.
    bool hostTaken = false;
    bool joinsBar = false;
    // Set while the bar slides along; the panel then rides its inner edge.
    std::optional<BarSlide> slide;
  };

  // Unset for a floating panel.
  void setEdge(std::optional<AttachedRevealDirection> edge) { m_edge = edge; }
  [[nodiscard]] bool attached() const noexcept { return m_edge.has_value(); }
  [[nodiscard]] float progress() const noexcept { return m_progress; }
  // The part of the card that has grown out of the edge.
  [[nodiscard]] LayoutRect revealed(LayoutRect card) const;
  // For a panel that takes over a shape already on screen.
  void skip() noexcept { m_progress = 1.0F; }

  // Adds the clip an attached panel slides in. Returns the parent for the panel's content.
  Node& mount(Node& root);
  void animate(
      AnimationManager& animations, Node& owner, float target, std::function<void()> onChange,
      std::function<void()> onFinished
  );
  void apply(const Frame& frame) const;

private:
  void applyAttached(const Frame& frame) const;
  void applyDetached(const Frame& frame) const;

  std::optional<AttachedRevealDirection> m_edge;
  float m_progress = 0.0F;
  AnimationManager::Id m_animation = 0;
  Node* m_clip = nullptr;
  Node* m_content = nullptr;
};
