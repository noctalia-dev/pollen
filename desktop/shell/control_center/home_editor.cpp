#include "shell/control_center/home_editor.h"

#include "config/config_types.h"
#include "i18n/i18n.h"
#include "shell/control_center/tabs/home_tab.h"
#include "ui/builders.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace control_center {
  namespace {
    using namespace shell::reorder;
    constexpr std::size_t kPicker = 2;

    auto& column(ControlCenterConfig& draft, std::size_t lane) { return lane == 0 ? draft.homeLeft : draft.homeRight; }

    bool canAdd(const ControlCenterConfig& draft, const std::string& id) {
      return id == pollen::desktop::ipc::control_center::kSpacer
          || (!std::ranges::contains(draft.homeLeft, id) && !std::ranges::contains(draft.homeRight, id));
    }

    LayoutRect bounds(const Node& node) {
      LayoutRect rect{.width = node.width(), .height = node.height()};
      Node::absolutePosition(&node, rect.x, rect.y);
      return rect;
    }

    LayoutRect clip(LayoutRect rect, LayoutRect viewport) {
      const auto top = std::clamp(rect.y, viewport.y, viewport.y + viewport.height);
      const auto bottom = std::clamp(rect.y + rect.height, top, viewport.y + viewport.height);
      return {rect.x, top, rect.width, bottom - top};
    }
  } // namespace

  HomeEditor::HomeEditor(std::unique_ptr<HomeTab> home, ControlCenterConfig& draft, wl_output* output)
      : m_home(std::move(home)), m_preview{.draft = draft, .output = output} {}

  HomeEditor::~HomeEditor() { unmount(); }

  void HomeEditor::unmount() {
    if (!m_overlay) {
      return;
    }
    m_overlay.reset();
    m_home->onClose();
    m_preview.columns = {};
    m_choices.clear();
    m_items.clear();
    m_targets.clear();
  }

  void HomeEditor::mount(
      Node& scene, InputDispatcher::CursorShapeCallback cursor, const Config& config, float top, float bottom
  ) {
    constexpr float pickerWidth = 288.F;
    constexpr float fullWidth = kBaseWidth + Style::spaceMd + pickerWidth;
    m_scale = std::min(config.accessibility.uiScale, std::max(1.F, scene.width() - 2 * Style::spaceMd) / fullWidth);
    const float height = std::min(12 * Style::controlHeightLg * m_scale, std::max(1.F, bottom - top));
    const float x = std::round((scene.width() - fullWidth * m_scale) * .5F);
    const float y = std::round(top + (bottom - top - height) * .5F);
    const float inset = (Style::panelPadding + kViewInset) * m_scale;
    const float homeX = Style::rtl() ? x + (pickerWidth + Style::spaceMd) * m_scale : x;
    const float pickerX = Style::rtl() ? x : x + (kBaseWidth + Style::spaceMd) * m_scale;
    m_size = {kBaseWidth * m_scale - 2 * inset, std::max(1.F, height - 2 * Style::panelPadding * m_scale)};
    auto* body = scene.addChild(ui::node({.width = scene.width(), .height = scene.height(), .zIndex = 110}));
    auto* background = body->addChild(
        ui::box(
            {.fill = colorSpecFromRole(ColorRole::Surface),
             .border = colorSpecFromRole(ColorRole::OutlineVariant),
             .styleRadius = Style::radiusXl,
             .styleRadiusScale = m_scale,
             .width = kBaseWidth * m_scale,
             .height = height}
        )
    );
    background->setPosition(homeX, y);
    m_preview.catalog = ControlRegistry::catalog(config);
    m_home->setContentScale(m_scale);
    m_home->setPreview(m_preview);
    auto view = m_home->create();
    view->setPosition(homeX + inset, y + Style::panelPadding * m_scale);
    view->setSize(m_size.width, m_size.height);
    body->addChild(std::move(view));
    m_home->setActive(true);
    body->addChild(picker(pickerWidth * m_scale, height))->setPosition(pickerX, y);
    const std::array scrolls{m_preview.columns[0].scroll, m_preview.columns[1].scroll, m_picker};
    for (std::size_t i = 0; i < scrolls.size(); ++i) {
      scrolls[i]->bindState(&m_scroll[i]);
      scrolls[i]->setOnScrollChanged([this](float) { m_scrolled = true; });
    }
    // Leave the scroll views and toolbar in the normal input path until a control grabs the pointer.
    m_dragLayer = body->addChild(ui::node({.width = scene.width(), .height = scene.height(), .hitTestVisible = false}));
    m_overlay = std::make_unique<Overlay>(*m_dragLayer, m_scale, std::move(cursor), [this](Move move) {
      return accepts(move);
    });
  }

  std::unique_ptr<Flex> HomeEditor::picker(float width, float height) {
    const auto secondary = colorSpecFromRole(ColorRole::OnSurfaceVariant);
    const auto padding = Style::spaceMd * m_scale;
    auto card = ui::column(
        {.align = FlexAlign::Stretch,
         .gap = padding,
         .padding = padding,
         .fill = colorSpecFromRole(ColorRole::Surface),
         .styleRadius = Style::radiusXl,
         .styleRadiusScale = m_scale,
         .border = colorSpecFromRole(ColorRole::OutlineVariant),
         .width = width,
         .height = height},
        ui::label(
            {.text = i18n::tr("control-center.editor.add"),
             .font = {.size = Style::fontSizeTitle * m_scale, .weight = FontWeight::SemiBold}}
        ),
        ui::scrollView({.out = &m_picker, .contentScale = m_scale, .viewportPaddingV = 0, .flexGrow = 1.F}),
        ui::row(
            {.out = &m_remove,
             .align = FlexAlign::Center,
             .justify = FlexJustify::Center,
             .gap = Style::spaceSm * m_scale,
             .styleRadius = Style::radiusMd,
             .styleRadiusScale = m_scale,
             .border = colorSpecFromRole(ColorRole::OutlineVariant),
             .minHeight = Style::controlHeightLg * m_scale},
            ui::glyph({.glyph = "trash", .glyphSize = Style::baseGlyphSize * m_scale, .color = secondary}),
            ui::label(
                {.text = i18n::tr("control-center.editor.remove"),
                 .font = {.size = Style::fontSizeBody * m_scale},
                 .color = secondary}
            )
        )
    );
    auto* list = m_picker->content();
    list->setAlign(FlexAlign::Stretch);
    list->setGap(Style::spaceXs * m_scale);
    for (const auto& entry : m_preview.catalog) {
      if (!entry.available || !canAdd(m_preview.draft, entry.id)) {
        continue;
      }
      m_choices.push_back(entry.id);
      list->addChild(
          ui::row(
              {.align = FlexAlign::Center,
               .gap = Style::spaceSm * m_scale,
               .paddingH = Style::spaceSm * m_scale,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh),
               .styleRadius = Style::radiusMd,
               .styleRadiusScale = m_scale,
               .minHeight = Style::controlHeight * m_scale},
              ui::glyph(
                  {.glyph = entry.icon,
                   .glyphSize = Style::baseGlyphSize * m_scale,
                   .color = colorSpecFromRole(ColorRole::Primary)}
              ),
              ui::label(
                  {.text = entry.label,
                   .font = {.size = Style::fontSizeBody * m_scale},
                   .maxLines = 1,
                   .ellipsize = TextEllipsize::End,
                   .flexGrow = 1.F}
              ),
              ui::label(
                  {.text = i18n::tr(
                       entry.presentation == scripting::ControlPresentation::Tile ? "control-center.editor.tile"
                                                                                  : "control-center.editor.card"
                   ),
                   .font = {.size = Style::fontSizeCaption * m_scale},
                   .color = secondary,
                   .visible = entry.id != pollen::desktop::ipc::control_center::kSpacer}
              ),
              ui::glyph({.glyph = "grip-vertical", .glyphSize = Style::baseGlyphSize * m_scale, .color = secondary})
          )
      );
    }
    return card;
  }

  void HomeEditor::layout(Renderer& renderer) {
    if (!active()) {
      m_home->update(renderer);
      m_home->layout(renderer, m_size.width, m_size.height);
      syncGeometry();
    }
  }

  void HomeEditor::addColumn(std::size_t lane) {
    const auto& [scroll, entries] = m_preview.columns[lane];
    const auto viewport = scroll->contentViewportRect();
    const float bottom = viewport.y + viewport.height;
    const float thickness = std::min(viewport.height, Style::focusRingWidth * 2 * m_scale);
    const auto line = [&](float y) {
      return LayoutRect{
          viewport.x, std::clamp(y - thickness * .5F, viewport.y, bottom - thickness), viewport.width, thickness
      };
    };
    if (entries.empty()) {
      m_targets.push_back({{lane, 0}, viewport, line(viewport.y), viewport});
      return;
    }
    float start = viewport.y;
    for (std::size_t i = 0; i < entries.size();) {
      auto* first = entries[i].visible();
      const auto rect = bounds(*first);
      // A paired row shares one parent, while full-width cards are direct children of the list (editHome).
      const bool pair = i + 1 < entries.size()
          && entries[i + 1].visible()->parent() == first->parent()
          && first->parent() != scroll->content();
      const auto next = i + (pair ? 2 : 1);
      const float end = next == entries.size()
          ? bottom
          : std::clamp((rect.y + rect.height + bounds(*entries[next].visible()).y) * .5F, start, bottom);
      for (auto index = i; index < next; ++index) {
        auto* node = entries[index].visible();
        m_items.push_back({{lane, index}, clip(bounds(*node), viewport), node});
      }
      const float after = next == entries.size() ? rect.y + rect.height : end;
      const float mid = std::clamp(rect.y + rect.height * .5F, start, end);
      if (pair) {
        // The middle halves of the two tiles insert between them, including in right-to-left layouts.
        const float quarter = viewport.width * .25F;
        const float x = viewport.x;
        const float height = std::min(end, std::max(start, rect.y + rect.height)) - start;
        m_targets.push_back({{lane, i}, {Style::rtl() ? x + 3 * quarter : x, start, quarter, height}, line(start)});
        m_targets.push_back(
            {{lane, i + 1},
             {x + quarter, start, 2 * quarter, height},
             {x + 2 * quarter - thickness * .5F, start, thickness, height}}
        );
        m_targets.push_back({{lane, next}, {Style::rtl() ? x : x + 3 * quarter, start, quarter, height}, line(after)});
        m_targets.push_back({{lane, next}, {x, start + height, viewport.width, end - start - height}, line(after)});
      } else {
        m_targets.push_back({{lane, i}, {viewport.x, start, viewport.width, mid - start}, line(start)});
        m_targets.push_back({{lane, next}, {viewport.x, mid, viewport.width, end - mid}, line(after)});
      }
      start = end;
      i = next;
    }
  }

  void HomeEditor::syncGeometry() {
    m_scrolled = false;
    m_items.clear();
    m_targets.clear();
    addColumn(0);
    addColumn(1);
    const auto viewport = m_picker->contentViewportRect();
    const auto& choices = m_picker->content()->children();
    for (std::size_t i = 0; i < choices.size(); ++i) {
      auto* node = choices[i].get();
      m_items.push_back({{kPicker, i}, clip(bounds(*node), viewport), node});
    }
    const auto trash = bounds(*m_remove);
    const float thickness = Style::focusRingWidth * 2 * m_scale;
    m_targets.push_back({{kPicker, 0}, trash, {trash.x, trash.y + trash.height - thickness, trash.width, thickness}});
    m_overlay->sync(m_items, m_targets, m_overlay->dragging());
  }

  bool HomeEditor::accepts(Move move) const {
    const auto [from, to] = move;
    const auto& draft = m_preview.draft;
    if (from.lane == kPicker) {
      return to.lane != kPicker
          && canAdd(draft, m_choices[from.index])
          && to.index <= column(m_preview.draft, to.lane).size();
    }
    auto& source = column(m_preview.draft, from.lane);
    return to.lane == kPicker ? from.index < source.size()
                              : canMoveItem(source, from.index, column(m_preview.draft, to.lane), to.index);
  }

  bool HomeEditor::apply(Move move) {
    if (!accepts(move)) {
      return false;
    }
    const auto [from, to] = move;
    auto& draft = m_preview.draft;
    if (to.lane == kPicker) {
      auto& source = column(draft, from.lane);
      source.erase(source.begin() + static_cast<std::ptrdiff_t>(from.index));
    } else {
      auto& destination = column(draft, to.lane);
      if (from.lane != kPicker) {
        return moveItem(column(draft, from.lane), from.index, destination, to.index);
      }
      destination.insert(destination.begin() + static_cast<std::ptrdiff_t>(to.index), m_choices[from.index]);
    }
    return true;
  }

  bool HomeEditor::scrollOnDrag(float x, float y, float deltaMs) {
    if (!m_overlay || !m_overlay->dragging()) {
      return false;
    }
    for (const auto& column : m_preview.columns) {
      auto& scroll = *column.scroll;
      const auto r = scroll.contentViewportRect();
      if (!scroll.scrollable() || x < r.x || x >= r.x + r.width || y < r.y || y >= r.y + r.height) {
        continue;
      }
      const float edge = std::min(Style::controlHeight * m_scale, r.height * .5F);
      const float distance = y - std::clamp(y, r.y + edge, r.y + r.height - edge);
      const float before = scroll.scrollOffset();
      scroll.setScrollOffset(before + distance * std::clamp(deltaMs, 1.F, 50.F) * .012F);
      if (before != scroll.scrollOffset()) {
        // The insertion target changes even when the pointer stays still.
        onPointerEvent({.type = PointerEvent::Type::Motion, .sx = x, .sy = y});
        return true;
      }
    }
    return false;
  }

  bool HomeEditor::onPointerEvent(const PointerEvent& event) {
    if (m_scrolled) {
      syncGeometry();
    }
    if (event.type == PointerEvent::Type::Button && event.button == BTN_RIGHT && event.pressed && !active()) {
      for (const auto& item : m_items) {
        const auto& r = item.hit;
        if (item.position.lane != kPicker
            && event.sx >= r.x
            && event.sx < r.x + r.width
            && event.sy >= r.y
            && event.sy < r.y + r.height) {
          return apply({item.position, {kPicker, 0}});
        }
      }
    }
    const auto move = m_overlay->onPointerEvent(event);
    if (event.type == PointerEvent::Type::Button && event.button == BTN_LEFT) {
      if (active()) {
        // Stop any wheel animation before the drag starts.
        for (auto* view : {m_preview.columns[0].scroll, m_preview.columns[1].scroll, m_picker}) {
          view->setScrollOffset(view->scrollOffset());
        }
      } else {
        syncGeometry();
      }
    }
    m_dragLayer->setHitTestVisible(active());
    return move && apply(*move);
  }
} // namespace control_center
