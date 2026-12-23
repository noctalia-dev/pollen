#pragma once

#include "render/animation/animation_manager.h"
#include "render/scene/node.h"
#include "shell/panel/attached_panel_context.h"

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
    const LayoutRect& card;
    float backgroundOpacity = 1.0F;
    // Set once the bar the panel is joined to stands still; the compositor then joins both surfaces.
    const LayerSurface* settledHost = nullptr;
    bool joinsBar = false;
    // Keeps the scene in place without its material.
    bool hidden = false;
  };

  // Unset for a floating panel.
  void setEdge(std::optional<AttachedRevealDirection> edge) { m_edge = edge; }
  [[nodiscard]] bool attached() const noexcept { return m_edge.has_value(); }
  [[nodiscard]] float progress() const noexcept { return m_progress; }

  // Adds the clip an attached panel slides in. Returns the parent for the panel's content.
  Node& mount(Node& root);
  void animate(
      AnimationManager& animations, Node& owner, float target, std::function<void()> onChange,
      std::function<void()> onFinished
  );
  void apply(const Frame& frame) const;
  // The scene and its animations are gone.
  void reset() { *this = {}; }

private:
  void applyAttached(const Frame& frame) const;
  void applyDetached(const Frame& frame) const;

  std::optional<AttachedRevealDirection> m_edge;
  float m_progress = 0.0F;
  AnimationManager::Id m_animation = 0;
  Node* m_clip = nullptr;
  Node* m_content = nullptr;
};
