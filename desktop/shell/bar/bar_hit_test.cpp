#include "shell/bar/bar_hit_test.h"

#include "render/scene/node.h"
#include "shell/bar/bar_instance.h"
#include "shell/bar/bar_reserved_zone.h"
#include "ui/controls/flex.h"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace {
  constexpr std::int32_t kAutoHideTriggerPx = 3;

  Widget* widgetAtPoint(const std::vector<std::unique_ptr<Widget>>& widgets, float sceneX, float sceneY) {
    for (const auto& widgetPtr : std::views::reverse(widgets)) {
      auto* widget = widgetPtr.get();
      if (widget == nullptr
          || widget->isBarClickThrough()
          || widget->barPointerSuppressed()
          || widget->outerNode() == nullptr
          || !widget->outerNode()->visible()) {
        continue;
      }
      // Bounds only, never Node::hitTest: hit outsets deliberately extend a widget's clickable
      // band past its ink (section_layout.cpp applies the hover pill padding that way), and treating that
      // band as "on a widget" would carve unreachable holes out of the empty space.
      if (pointInsideNode(widget->outerNode(), sceneX, sceneY)) {
        return widget;
      }
    }
    for (const auto& widgetPtr : std::views::reverse(widgets)) {
      auto* widget = widgetPtr.get();
      if (widget == nullptr || widget->isBarClickThrough() || widget->barPointerSuppressed()) {
        continue;
      }
      auto* root = widget != nullptr ? widget->outerNode() : nullptr;
      auto* bounds = widget != nullptr ? widget->layoutBoundsNode() : nullptr;
      if (root == nullptr || bounds == nullptr || bounds == root || root->parent() != bounds || !bounds->visible()) {
        continue;
      }
      if (pointInsideNode(bounds, sceneX, sceneY)) {
        return widget;
      }
    }
    return nullptr;
  }

  Widget* widgetAtPoint(const BarInstance& instance, float sceneX, float sceneY) {
    // Lifted items can sit outside their resting widget. Respect the slot and viewport clips.
    if (instance.inwardOutset > 0 && !pointInsideNode(instance.contentClip, sceneX, sceneY)) {
      if (auto* widget = instance.hover.widgetFor(Node::hitTest(instance.sceneRoot.get(), sceneX, sceneY))) {
        return widget;
      }
    }
    for (const auto& lane : std::views::reverse(instance.lanes)) {
      if (auto* widget = widgetAtPoint(lane.widgets, sceneX, sceneY); widget != nullptr) {
        return widget;
      }
    }
    return nullptr;
  }

  InputRect intersectInput(InputRect a, InputRect b) {
    const int x = std::max(a.x, b.x);
    const int y = std::max(a.y, b.y);
    return {x, y, std::min(a.x + a.width, b.x + b.width) - x, std::min(a.y + a.height, b.y + b.height) - y};
  }

  InputRect sceneBounds(const Node& node) {
    float x, y;
    Node::absolutePosition(&node, x, y);
    return InputRect::fromLayout({.x = x, .y = y, .width = node.width(), .height = node.height()});
  }

} // namespace

bool pointInsideNode(const Node* node, float sceneX, float sceneY) {
  if (node == nullptr) {
    return false;
  }
  float localX = 0.0F;
  float localY = 0.0F;
  if (!Node::mapFromScene(node, sceneX, sceneY, localX, localY)) {
    return false;
  }
  return localX >= 0.0F && localX < node->width() && localY >= 0.0F && localY < node->height();
}

bool isBarEmptySpace(const BarInstance& instance, float sceneX, float sceneY) {
  const auto& body = instance.body;
  const bool vertical = instance.barConfig.position == "left" || instance.barConfig.position == "right";
  const double along = vertical ? sceneY : sceneX;
  const int start = vertical ? body.y : body.x;
  if (along < start || along >= start + (vertical ? body.height : body.width)) {
    return false;
  }
  if (widgetAtPoint(instance, sceneX, sceneY) != nullptr) {
    return false;
  }
  return std::ranges::any_of(
             instance.lanes, [&](const BarLane& lane) { return pointInsideNode(lane.section, sceneX, sceneY); }
         )
      || pointInsideNode(instance.sceneRoot.get(), sceneX, sceneY);
}

void appendBarInputRegion(const BarInstance& instance, std::vector<InputRect>& rects) {
  const InputRect surface{
      0, 0, static_cast<int>(instance.surface->width()), static_cast<int>(instance.surface->height())
  };
  const auto& cfg = instance.barConfig;
  const bool vertical = cfg.position == "left" || cfg.position == "right";
  const bool autoHide = cfg.isAutoHideEnabled();
  const bool triggerOnly = instance.waitsForEdgeTrigger();
  const auto body = intersectInput(instance.body, surface);
  if (body.width <= 0 || body.height <= 0) {
    return;
  }

  if (autoHide) {
    const auto addStrip = [&](const InputRect& span, int depth) {
      const int strip = std::min(vertical ? surface.width : surface.height, depth);
      if (strip <= 0) {
        return;
      }
      if (vertical) {
        rects.push_back({cfg.position == "right" ? surface.width - strip : 0, span.y, strip, span.height});
      } else {
        rects.push_back({span.x, cfg.position == "bottom" ? surface.height - strip : 0, span.width, strip});
      }
    };
    // Keep the trigger under the pointer during reveal so it can travel along the edge to the bar.
    if (instance.pointerHideAllowed()) {
      addStrip(surface, kAutoHideTriggerPx);
    }
    if (triggerOnly) {
      return;
    }
    addStrip(body, barAutoHideEdgeGutter(cfg));
  }

  const bool overflow = instance.inwardOutset > 0 && instance.attachedPopupCount == 0;
  if (!cfg.emptySpace.clickThrough) {
    rects.push_back(body);
    if (!overflow) {
      return;
    }
  }
  auto inputBand = [&](const Node& node) {
    const auto rect = sceneBounds(node);
    const auto outset = node.hitTestOutset();
    const int before = static_cast<int>(std::ceil(vertical ? outset.top : outset.left));
    const int after = static_cast<int>(std::ceil(vertical ? outset.bottom : outset.right));
    return vertical ? InputRect{body.x, rect.y - before, body.width, rect.height + before + after}
                    : InputRect{rect.x - before, body.y, rect.width + before + after, body.height};
  };
  for (const auto& [slot, section, widgets, runs] : instance.lanes) {
    if (widgets.empty() || !slot) {
      continue;
    }
    const auto exposed = intersectInput(sceneBounds(*slot), surface);
    if ((vertical ? exposed.height : exposed.width) <= 0) {
      continue;
    }
    // Keep the route from the trigger to the resting widget available throughout a slide.
    const auto lane = intersectInput(inputBand(*slot), body);
    for (const auto& widget : widgets) {
      const Node* node = widget->outerNode();
      if (!node
          || !node->visible()
          || !node->participatesInLayout()
          || !node->hitTestVisible()
          || widget->isBarClickThrough()
          || node->width() <= 0.0F
          || node->height() <= 0.0F) {
        continue;
      }
      if (cfg.emptySpace.clickThrough) {
        const auto rect = intersectInput(inputBand(*node), lane);
        if (rect.width > 0 && rect.height > 0) {
          rects.push_back(rect);
        }
      }
      if (!overflow || !widget->barOverflowAllowed()) {
        continue;
      }
      const auto first = rects.size();
      widget->appendOverflowInput(rects);
      auto write = first;
      for (auto i = first; i < rects.size(); ++i) {
        const auto visible = intersectInput(rects[i], slot->clipChildren() ? exposed : surface);
        if (visible.width > 0 && visible.height > 0) {
          rects[write++] = visible;
        }
      }
      rects.resize(write);
    }
  }
}
