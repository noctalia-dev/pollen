#pragma once

#include "render/animation/animation_manager.h"
#include "render/scene/node.h"
#include "shell/panel/panel_placement.h"
#include "wayland/surface.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

class Panel;
class Renderer;
namespace panel_resize {
  class Collapse;
}

// The visible card inside the panel's surface: its size, how it follows the content, and the content's place in it.
// The surface is reserved once at the maximum size. Each axis keeps its edge or click anchor as the card grows and
// shrinks inside that surface.
class PanelCard {
public:
  struct Options {
    // Follow the content up to the reserved size.
    bool fitContent = false;
    // Filled axes follow the compositor-configured size.
    bool fillWidth = false;
    bool fillHeight = false;
  };

  // What a panel leaves to the one that replaces it in the same spot, in output coordinates.
  struct Previous {
    LayoutRect card;
    std::unique_ptr<Node> content;
    float contentX = 0.0F;
    float contentY = 0.0F;
  };

  // onMoved: the card has a new rect; its input and material have to follow.
  // onContentChanged: a view change needs the panel updated again.
  PanelCard(AnimationManager& animations, std::function<void()> onMoved, std::function<void()> onContentChanged);

  void setOptions(const Options& options) { m_options = options; }
  // Takes over everything but the size of the card, which follows the content.
  void setPlacement(const panel_placement::Placement& placement);
  // Sizes the card before there is a scene.
  void setInitialSize(float width, float height) { m_rect = bounds(width, height); }
  void mount(Panel& panel, Node& root, Node& content);

  // Surface-local.
  [[nodiscard]] const LayoutRect& rect() const noexcept { return m_rect; }
  // Differs from rect() while the card grows out of the previous panel's.
  [[nodiscard]] LayoutRect shownRect() const;
  [[nodiscard]] float morphProgress() const noexcept { return m_morph; }
  [[nodiscard]] InputRect outputRect() const;
  [[nodiscard]] std::optional<float> clickX() const noexcept { return m_x.anchor; }
  [[nodiscard]] std::optional<float> clickY() const noexcept { return m_y.anchor; }
  [[nodiscard]] bool fitsContent() const noexcept { return m_options.fitContent; }
  [[nodiscard]] const Node& content() const noexcept { return *m_content; }

  void resize(float width, float height);
  // Starts from the previous panel's card and fades from its content to this panel's.
  void morphFrom(Previous previous);
  // shown: surface-local.
  [[nodiscard]] Previous handOver(LayoutRect shown, std::unique_ptr<Node> content) const;
  // Fills the configured extent or shrinks a fixed card to fit a smaller surface.
  void fitSurface(int width, int height);
  void placeContent();
  // previous: the content before this update, clipped away while the card shrinks.
  void layout(Renderer& renderer, bool contentUpdated, std::unique_ptr<Node> previous);

private:
  struct Axis {
    using Align = panel_placement::Align;
    int origin = 0;
    int extent = 0;
    float target = 0.0F;
    SpringState size;
    Align align = Align::Center;
    std::optional<float> anchor;
    panel_placement::Snap snap;

    float offset(float length) const {
      const float slack = std::max(0.0F, static_cast<float>(extent) - length);
      if (anchor) {
        return snap.apply(std::clamp(*anchor - static_cast<float>(origin) - length * 0.5F, 0.0F, slack), slack);
      }
      return align == Align::Center ? snap.apply(slack * 0.5F, slack) : (align == Align::End ? slack : 0.0F);
    }
  };

  LayoutRect bounds(float width, float height) const { return {m_x.offset(width), m_y.offset(height), width, height}; }
  void fitContent(Renderer& renderer, bool contentUpdated, std::unique_ptr<Node> previous);
  void finishCollapse();

  AnimationManager& m_animations;
  std::function<void()> m_onMoved;
  std::function<void()> m_onContentChanged;

  Options m_options;
  Axis m_x;
  Axis m_y;
  LayoutRect m_rect;
  LayoutRect m_morphFrom;
  float m_morph = 1.0F;
  float m_contentWidth = 0.0F;
  float m_contentHeight = 0.0F;
  Panel* m_panel = nullptr;
  Node* m_root = nullptr;
  Node* m_content = nullptr;
  AnimationManager::Id m_animation = 0;
  panel_resize::Collapse* m_collapse = nullptr;
};
