#include "controls/ui_parts.h"
#include "cursor-shape-v1-client-protocol.h"

#include <cmath>
#include <format>

namespace pollen::parts {
  namespace {
    class DisplayMap final : public Box {
    public:
      DisplayMap(Model& model, float width, bool editable, std::function<void()> onChange)
          : m_model(model), m_layout(model.displayLayout()), m_onChange(std::move(onChange)) {
        const bool multiple = m_layout.size() > 1;
        setSize(width, multiple ? std::clamp(width * .36F, 252.F, 308.F) : 148.F);
        setStyleRadius(8);
        setFill(colorSpecFromRole(ColorRole::Surface));
        setClipChildren(true);
        if (m_layout.empty()) {
          return;
        }
        const int left = std::ranges::min(m_layout, {}, [](const auto& r) { return r.position.x; }).position.x;
        const int top = std::ranges::min(m_layout, {}, [](const auto& r) { return r.position.y; }).position.y;
        const float spanX = static_cast<float>(std::ranges::max(m_layout, {}, &DisplayRect::right).right() - left);
        const float spanY = static_cast<float>(std::ranges::max(m_layout, {}, &DisplayRect::bottom).bottom() - top);
        // Leave room to move a display to either side without zooming or panning during the drag.
        const float spareX =
            multiple ? 2.F * static_cast<float>(std::ranges::max(m_layout, {}, &DisplayRect::width).width) : 0;
        const float spareY =
            multiple ? 2.F * static_cast<float>(std::ranges::max(m_layout, {}, &DisplayRect::height).height) : 0;
        m_zoom = std::min((width - 24) / (spanX + spareX), (height() - 24) / (spanY + spareY));
        const float originX = (width - spanX * m_zoom) / 2 + 2;
        const float originY = (height() - spanY * m_zoom) / 2 + 2;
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
          const float w = std::max(1.F, static_cast<float>(rect.width) * m_zoom - 4);
          const float h = std::max(1.F, static_cast<float>(rect.height) * m_zoom - 4);
          const bool selected = rect.index == model.selectedDisplay();
          auto tile = ui::button({
              .text = std::to_string(rect.index + 1),
              .fontSize = std::min({28.F, w * .5F, h * .45F}),
              .controlHeight = h,
              .selected = selected,
              .customPalette = palette,
              .tooltip = std::format("{}  ·  {} × {}", name, rect.width, rect.height),
              .maxWidth = w,
              .padding = 0,
              .styleRadius = 7,
              .width = w,
              .height = h,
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
          m_tiles.push_back(tile.get());
          place(
              *this, std::move(tile), originX + static_cast<float>(rect.position.x - left) * m_zoom,
              originY + static_cast<float>(rect.position.y - top) * m_zoom
          );
        }
      }

    private:
      void finishDrag(Button& tile) {
        tile.setTranslate(0, 0);
        tile.setZIndex(0);
        for (std::size_t i = 0; i < m_tiles.size(); ++i) {
          m_tiles[i]->setSelected(m_layout[i].index == m_model.selectedDisplay());
        }
        m_drag.reset();
      }

      void enableDrag(Button& tile, std::size_t slot) {
        tile.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE);
        tile.setOnPress([this, &tile, slot](float x, float y, bool pressed) {
          if (pressed) {
            m_drag = Drag{x, y, m_layout[slot].position};
            tile.setZIndex(1);
            for (auto* other : m_tiles) {
              other->setSelected(other == &tile);
            }
          } else if (m_drag) {
            const auto target = m_drag->target;
            finishDrag(tile);
            const auto& rect = m_layout[slot];
            if (rect.position != target && m_model.moveDisplay(rect.index, target)) {
              m_model.selectDisplay(rect.index);
              m_onChange();
            }
          }
        });
        tile.setOnPointerMotion([this, &tile, slot](float x, float y) {
          if (!m_drag || !tile.inputArea()->pressed()) {
            return;
          }
          // Pointer events are relative to the moving tile, including its paint translation.
          const float dx =
              std::clamp(tile.translateX() + x - m_drag->grabX, -tile.x(), width() - tile.width() - tile.x());
          const float dy =
              std::clamp(tile.translateY() + y - m_drag->grabY, -tile.y(), height() - tile.height() - tile.y());
          const auto& rect = m_layout[slot];
          if (std::hypot(dx, dy) < 3) {
            m_drag->target = rect.position;
            tile.setTranslate(0, 0);
            return;
          }
          DisplayPosition target{
              rect.position.x + static_cast<int>(std::round(dx / m_zoom)),
              rect.position.y + static_cast<int>(std::round(dy / m_zoom))
          };
          m_drag->target = snapDisplay(m_layout, rect, target, static_cast<int>(6 / m_zoom));
          const float sx = static_cast<float>(m_drag->target.x - rect.position.x) * m_zoom;
          const float sy = static_cast<float>(m_drag->target.y - rect.position.y) * m_zoom;
          if (std::hypot(dx - sx, dy - sy) <= 7) {
            tile.setTranslate(sx, sy);
          } else {
            tile.setTranslate(dx, dy);
          }
        });
        tile.inputArea()->setOnCancel([this, &tile] { finishDrag(tile); });
      }

      struct Drag {
        float grabX, grabY;
        DisplayPosition target;
      };
      Model& m_model;
      std::vector<DisplayRect> m_layout;
      std::vector<Button*> m_tiles;
      std::function<void()> m_onChange;
      std::optional<Drag> m_drag;
      float m_zoom = 1;
    };
  } // namespace

  std::unique_ptr<Box> displayMap(Model& model, float width, bool editable, std::function<void()> onChange) {
    return std::make_unique<DisplayMap>(model, width, editable, std::move(onChange));
  }
} // namespace pollen::parts
