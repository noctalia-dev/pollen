#include "shell/controls/reorder.h"

#include "render/scene/input_area.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/drag_source.h"
#include "ui/controls/drop_zone.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_seat.h"

#include <limits>
#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

namespace shell::reorder {
  namespace {
    void place(Node& node, LayoutRect rect) {
      node.setPosition(rect.x, rect.y);
      node.setSize(rect.width, rect.height);
    }

    bool sameBounds(LayoutRect a, LayoutRect b) {
      return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
    }
  } // namespace

  Overlay::Overlay(
      Node& root, float scale, InputDispatcher::CursorShapeCallback cursor, std::function<bool(Move)> accepts
  )
      : m_layer(root.addChild(std::make_unique<Node>())), m_preview(m_layer->addChild(std::make_unique<Node>())),
        m_accepts(std::move(accepts)) {
    m_layer->setParticipatesInLayout(false);
    m_layer->setZIndex(std::numeric_limits<std::int32_t>::max());
    m_preview->setZIndex(2);
    m_preview->setHitTestVisible(false);
    m_layer->insertChildAt(0, ui::box({.out = &m_highlight, .styleRadius = Style::radiusSm * scale, .visible = false}));
    m_highlight->setHitTestVisible(false);
    m_layer->addChild(makeListDropIndicator(scale, &m_marker));
    m_marker->setHitTestVisible(false);
    m_input.setSceneRoot(m_layer);
    m_input.setCursorShapeCallback(std::move(cursor));
    m_controller.setOverlayRoot(m_preview);
    m_controller.setScale(scale);
    m_controller.setDropCallback([this](const std::string&, const std::string& payload, const std::string& value) {
      m_pending = Move{m_sources[std::stoul(payload)].item.position, m_zones[std::stoul(value)].position};
    });
  }

  Overlay::~Overlay() {
    cancel();
    m_input.setSceneRoot(nullptr);
    m_controller.setOverlayRoot(nullptr);
    m_layer->parent()->removeChild(m_layer);
  }

  void Overlay::sync(std::span<const Item> items, std::span<const Target> targets, bool scrolling) {
    auto* root = m_layer->parent();
    m_layer->setFrameSize(root->width(), root->height());
    m_preview->setFrameSize(root->width(), root->height());
    if (active()) {
      const auto pressed = std::ranges::find(m_sources, m_controller.activeSource(), &Source::node)->item.position;
      const auto sameSource = [pressed, scrolling](const Source& source, const Item& item) {
        return source.item.position == item.position
            && source.item.content == item.content
            && (scrolling || item.position != pressed || sameBounds(source.item.hit, item.hit));
      };
      if (!std::ranges::equal(m_sources, items, sameSource)
          || !std::ranges::equal(m_zones, targets, {}, &Zone::position, &Target::position)) {
        cancel();
      }
    }
    while (m_sources.size() > items.size()) {
      m_layer->removeChild(m_sources.back().node);
      m_sources.pop_back();
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (i == m_sources.size()) {
        auto node = std::make_unique<DragSource>(&m_controller);
        node->setDragType("reorder");
        node->setPayload(std::to_string(i));
        node->setSourceOpacity(0.F);
        node->setClipChildren(true);
        m_sources.push_back({items[i], node.get()});
        // Keep siblings in z order so hit testing never sorts them on motion.
        m_layer->insertChildAt(i, std::move(node));
      }
      auto& source = m_sources[i];
      source.item = items[i];
      // Keep the grab and clipped preview fixed while scrolling (home_controls_test).
      if (!scrolling || source.node != m_controller.activeSource()) {
        place(*source.node, items[i].hit);
      }
    }
    while (m_zones.size() > targets.size()) {
      auto& zone = m_zones.back();
      if (zone.hint) {
        m_layer->removeChild(zone.hint);
      }
      m_layer->removeChild(zone.node);
      m_zones.pop_back();
    }
    for (std::size_t i = 0; i < targets.size(); ++i) {
      const auto& target = targets[i];
      if (i == m_zones.size()) {
        auto node = std::make_unique<DropZone>(&m_controller);
        node->setAccepts({"reorder"});
        node->setOnDrop("reorder");
        node->setValue(std::to_string(i));
        node->setZIndex(1);
        node->setOpacity(0.F);
        node->setHitTestVisible(false);
        m_zones.push_back({target.position, target.line, node.get()});
        m_layer->insertChildAt(m_sources.size() + 1 + i, std::move(node));
      }
      auto& zone = m_zones[i];
      zone.position = target.position;
      zone.line = target.line;
      place(*zone.node, target.hit);
      if (target.hint.width > 0.F && target.hint.height > 0.F) {
        if (!zone.hint) {
          m_layer->insertChildAt(
              m_sources.size() + m_zones.size() + 1,
              ui::box(
                  {.out = &zone.hint,
                   .border = colorSpecFromRole(ColorRole::OutlineVariant),
                   .borderWidth = Style::focusRingWidth,
                   .styleRadius = Style::radiusSm}
              )
          );
          zone.hint->setZIndex(1);
          zone.hint->setHitTestVisible(false);
        }
        place(*zone.hint, target.hint);
        zone.hint->setVisible(true);
      } else if (zone.hint) {
        zone.hint->setVisible(false);
      }
    }
    m_input.syncPointerHover();
    updateVisuals();
  }

  void Overlay::updateVisuals() {
    auto* pressed = m_controller.activeSource();
    const auto highlighted = std::ranges::find_if(m_sources, [&](const Source& source) {
      return pressed ? pressed == source.node : m_input.hoveredArea() == source.node->inputArea();
    });
    m_highlight->setVisible(highlighted != m_sources.end());
    if (highlighted != m_sources.end()) {
      place(*m_highlight, highlighted->item.hit);
      m_highlight->setFill(
          interactionOverlay(colorSpecFromRole(ColorRole::OnSurface), pressed ? Interaction::Press : Interaction::Hover)
      );
    }
    auto* target = m_controller.currentTarget();
    m_marker->setVisible(target != nullptr);
    if (target) {
      place(*m_marker, std::ranges::find(m_zones, target, &Zone::node)->line);
    }
    if (m_controller.state() != DragDropController::State::Dragging) {
      return;
    }
    const auto& entry = std::ranges::find(m_sources, pressed, &Source::node)->item;
    // The controller previews the transparent source; only its clipped children paint in the proxy.
    for (auto& part : m_sources) {
      if (part.item.position != entry.position) {
        continue;
      }
      auto* content = part.item.content;
      if (!part.proxy) {
        if (std::ranges::any_of(m_sources, [content](const Source& s) {
              return s.proxy && s.item.content == content;
            })) {
          continue;
        }
        part.proxy = static_cast<RenderProxyNode*>(pressed->addChild(std::make_unique<RenderProxyNode>(content)));
        float x, y;
        Node::absolutePosition(content, x, y);
        part.proxy->setPosition(x - entry.hit.x, y - entry.hit.y);
        part.proxy->setFrameSize(content->width(), content->height());
      }
    }
  }

  void Overlay::clearDrag() {
    for (auto& zone : m_zones) {
      zone.node->setHitTestVisible(false);
    }
    for (auto& source : m_sources) {
      if (source.proxy) {
        source.proxy->parent()->removeChild(source.proxy);
        source.proxy = nullptr;
      }
    }
    m_marker->setVisible(false);
  }

  void Overlay::cancel() {
    m_input.pointerLeave();
    m_controller.cancel();
    clearDrag();
    m_highlight->setVisible(false);
  }

  std::optional<Move> Overlay::onPointerEvent(const PointerEvent& event) {
    const auto x = static_cast<float>(event.sx);
    const auto y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_input.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      cancel();
      return std::nullopt;
    case PointerEvent::Type::Motion:
      m_input.pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      if (event.button != BTN_LEFT) {
        return std::nullopt;
      }
      m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      if (auto* source = m_controller.activeSource()) {
        const auto from = std::ranges::find(m_sources, source, &Source::node)->item.position;
        for (auto& zone : m_zones) {
          zone.node->setHitTestVisible(m_accepts({from, zone.position}));
        }
      } else {
        clearDrag();
        m_input.syncPointerHover();
      }
      break;
    case PointerEvent::Type::Axis:
      return std::nullopt;
    }
    updateVisuals();
    return std::exchange(m_pending, std::nullopt);
  }
} // namespace shell::reorder
