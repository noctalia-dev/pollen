#include "cursor-shape-v1-client-protocol.h"
#include "render/animation/animation_manager.h"
#include "ui/ui_parts.h"

#include <cmath>
#include <format>

namespace pollen::parts {
  namespace {
    class DisplayMap final : public Box {
    public:
      DisplayMap(Model& model, float width, bool editable, std::function<void()> onChange, DisplayDrag drag)
          : m_model(model), m_layout(model.displayLayout()), m_onChange(std::move(onChange)),
            m_feedback(std::move(drag)) {
        const bool multiple = m_layout.size() > 1;
        setSize(width, multiple ? std::clamp(width * .36F, 252.F, 308.F) : 148.F);
        setStyleRadius(8);
        setFill(colorSpecFromRole(ColorRole::Surface));
        setClipChildren(true);
        if (m_layout.empty()) {
          return;
        }
        auto palette = Button::defaultPalette(ButtonVariant::Secondary);
        palette.normal = {
            colorSpecFromRole(ColorRole::SurfaceContainerHigh), colorSpecFromRole(ColorRole::OutlineVariant),
            colorSpecFromRole(ColorRole::OnSurface)
        };
        palette.hover = {
            colorSpecFromRole(ColorRole::SurfaceContainerHighest), colorSpecFromRole(ColorRole::Primary),
            colorSpecFromRole(ColorRole::OnSurface)
        };
        palette.selected = palette.pressed = Button::defaultPalette(ButtonVariant::Primary).normal;
        for (std::size_t slot = 0; slot < m_layout.size(); ++slot) {
          const auto& rect = m_layout[slot];
          const auto& name = model.monitors()[rect.index].name;
          const bool selected = rect.index == model.selectedDisplay();
          auto tile = ui::button({
              .text = std::to_string(rect.index + 1),
              .selected = selected,
              .customPalette = palette,
              .tooltip = std::format("{}  ·  {} × {}", name, rect.width, rect.height),
              .padding = 0,
              .styleRadius = Style::radiusMd,
              .onClick = [this, index = rect.index] {
                if (index != m_model.selectedDisplay()) {
                  m_model.selectDisplay(index);
                  m_onChange();
                }
              },
          });
          tile->setTabStop(true);
          tile->inputArea()->setTabFocusKey("display-" + name);

          if (editable && !model.displayPreviewing() && multiple) {
            enableDrag(*tile, slot);
          }
          m_tiles.push_back(place(*this, std::move(tile), 0, 0));
        }
        auto contact = box(ColorRole::Primary, 0, 0, 1.5F);
        contact->setHitTestVisible(false);
        contact->setZIndex(2);
        contact->setVisible(false);
        m_contact = place(*this, std::move(contact), 0, 0);
        arrange(fit());
      }

    private:
      struct View {
        float x, y, zoom;
      };

      View fit() const {
        int left = m_layout.front().position.x, top = m_layout.front().position.y;
        int right = m_layout.front().right(), bottom = m_layout.front().bottom();
        for (const auto& rect : m_layout) {
          left = std::min(left, rect.position.x);
          top = std::min(top, rect.position.y);
          right = std::max(right, rect.right());
          bottom = std::max(bottom, rect.bottom());
        }
        const auto spanX = static_cast<float>(right - left);
        const auto spanY = static_cast<float>(bottom - top);
        // Leave a strip on every side for a screen crossing to the far edge.
        const float margin = m_layout.size() > 1 ? std::min(48.F, height() * .16F) : 12.F;
        const float zoom = std::min((width() - 2 * margin) / spanX, (height() - 2 * margin) / spanY);
        return {
            (width() - spanX * zoom) / 2 - static_cast<float>(left) * zoom,
            (height() - spanY * zoom) / 2 - static_cast<float>(top) * zoom, zoom
        };
      }

      void arrange(View view) {
        m_view = view;
        for (std::size_t i = 0; i < m_layout.size(); ++i) {
          const auto& rect = m_layout[i];
          auto& tile = *m_tiles[i];
          const float w = std::max(1.F, static_cast<float>(rect.width) * view.zoom - 4);
          const float h = std::max(1.F, static_cast<float>(rect.height) * view.zoom - 4);
          tile.setMaxWidth(w);
          tile.setControlHeight(h);
          tile.setSize(w, h);
          tile.setFontSize(std::min({28.F, w * .5F, h * .45F}));
          tile.setPosition(
              view.x + static_cast<float>(rect.position.x) * view.zoom + 2,
              view.y + static_cast<float>(rect.position.y) * view.zoom + 2
          );
          centerVisibleNumber(tile);
        }
      }

      // Keep the number visible when the new edge extends beyond the fixed canvas.
      void centerVisibleNumber(Button& tile) const {
        const auto offset = [](float start, float size, float extent) {
          return (std::max(0.F, -start) - std::max(0.F, start + size - extent)) * .5F;
        };
        tile.label()->setTranslate(
            offset(tile.x() + tile.translateX(), tile.width(), width()),
            offset(tile.y() + tile.translateY(), tile.height(), height())
        );
      }

      // Keep the grab, the diagram scale and all other tiles fixed until release (dragDisplay).
      struct Drag {
        float grabX, grabY;
        DisplayPosition target;
        float lastX = 0, lastY = 0, dx = 0, dy = 0;
        bool precise = false, started = false;
      };

      void showContact(std::size_t slot, DisplayPosition target) {
        auto moving = m_layout[slot];
        moving.position = target;
        for (std::size_t i = 0; i < m_layout.size(); ++i) {
          if (i == slot) {
            continue;
          }
          const auto& other = m_layout[i];
          const int left = std::max(moving.position.x, other.position.x);
          const int top = std::max(moving.position.y, other.position.y);
          const int w = std::min(moving.right(), other.right()) - left;
          const int h = std::min(moving.bottom(), other.bottom()) - top;
          if ((w == 0 && h > 0) || (h == 0 && w > 0)) {
            constexpr float thickness = 3;
            m_contact->setSize(
                w ? static_cast<float>(w) * m_view.zoom : thickness, h ? static_cast<float>(h) * m_view.zoom : thickness
            );
            m_contact->setPosition(
                m_view.x + static_cast<float>(left) * m_view.zoom - (w ? 0 : thickness / 2),
                m_view.y + static_cast<float>(top) * m_view.zoom - (h ? 0 : thickness / 2)
            );
            m_contact->setVisible(true);
            return;
          }
        }
        m_contact->setVisible(false);
      }

      void finishDrag(std::size_t slot, bool commit) {
        if (!m_drag) {
          return;
        }
        const auto drag = *m_drag;
        m_drag.reset();
        auto& tile = *m_tiles[slot];
        tile.setZIndex(0);
        m_contact->setVisible(false);
        auto& rect = m_layout[slot];
        if (commit && drag.started && m_model.moveDisplay(rect.index, drag.target)) {
          m_model.selectDisplay(rect.index);
          rect.position = drag.target;
          m_changed = true;
        } else if (m_feedback.onPosition) {
          m_feedback.onPosition(std::nullopt);
        }
        for (std::size_t i = 0; i < m_tiles.size(); ++i) {
          m_tiles[i]->setSelected(m_layout[i].index == m_model.selectedDisplay());
        }

        // Reframe the arrangement only after dropping the screen (dragDisplay).
        tile.setTranslate(0, 0);
        const auto from = m_view, to = fit();
        auto finish = [this] {
          if (std::exchange(m_changed, false)) {
            m_onChange();
          }
        };
        if (commit && drag.started && animationManager()) {
          arrange(from);
          animationManager()->animate(
              0, 1, Style::animFast, Easing::EaseOutCubic,
              [this, from, to](float t) {
                arrange({std::lerp(from.x, to.x, t), std::lerp(from.y, to.y, t), std::lerp(from.zoom, to.zoom, t)});
              },
              finish, this
          );
        } else {
          arrange(to);
          finish();
        }
      }

      void enableDrag(Button& tile, std::size_t slot) {
        tile.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE);
        tile.setOnPress([this, &tile, slot](float x, float y, bool pressed) {
          if (!pressed) {
            finishDrag(slot, true);
            return;
          }
          if (animationManager()) {
            animationManager()->cancelForOwner(this);
          }
          for (auto* other : m_tiles) {
            other->setSelected(other == &tile);
          }
          m_drag = Drag{x, y, m_layout[slot].position};
          tile.setZIndex(1);
        });
        tile.setOnPointerMotion([this, &tile, slot](float x, float y) {
          if (!m_drag || !tile.inputArea()->pressed()) {
            return;
          }
          auto& drag = *m_drag;
          const auto& rect = m_layout[slot];
          const float dx = tile.translateX() + x - drag.grabX;
          const float dy = tile.translateY() + y - drag.grabY;
          const bool precise = m_feedback.precise && m_feedback.precise();
          if (!drag.started && !precise && std::hypot(dx, dy) < 3) {
            return;
          }
          drag.started = true;
          if (precise != drag.precise) {
            // Change sensitivity at the current aligned position, including mid-drag.
            drag.dx = static_cast<float>(drag.target.x - rect.position.x);
            drag.dy = static_cast<float>(drag.target.y - rect.position.y);
            drag.precise = precise;
          }
          drag.dx += (dx - drag.lastX) / (precise ? 1.F : m_view.zoom);
          drag.dy += (dy - drag.lastY) / (precise ? 1.F : m_view.zoom);
          drag.lastX = dx;
          drag.lastY = dy;
          const DisplayPosition target{
              rect.position.x + static_cast<int>(std::round(drag.dx)),
              rect.position.y + static_cast<int>(std::round(drag.dy))
          };
          // Alignment is measured in canvas pixels. Shift leaves the shared edge
          // intact but removes every alignment magnet along it.
          const int tolerance = precise ? 0 : static_cast<int>(std::round(6.F / m_view.zoom));
          drag.target = snapDisplay(m_layout, rect, target, tolerance);
          tile.setTranslate(
              static_cast<float>(drag.target.x - rect.position.x) * m_view.zoom,
              static_cast<float>(drag.target.y - rect.position.y) * m_view.zoom
          );
          centerVisibleNumber(tile);
          showContact(slot, drag.target);
          if (m_feedback.onPosition) {
            m_feedback.onPosition(drag.target);
          }
        });
        tile.inputArea()->setOnCancel([this, slot] { finishDrag(slot, false); });
      }

      Model& m_model;
      std::vector<DisplayRect> m_layout;
      std::vector<Button*> m_tiles;
      std::function<void()> m_onChange;
      DisplayDrag m_feedback;
      std::optional<Drag> m_drag;
      View m_view{};
      Box* m_contact = nullptr;
      bool m_changed = false;
    };
  } // namespace

  std::unique_ptr<Box>
  displayMap(Model& model, float width, bool editable, std::function<void()> onChange, DisplayDrag drag) {
    return std::make_unique<DisplayMap>(model, width, editable, std::move(onChange), std::move(drag));
  }
} // namespace pollen::parts
