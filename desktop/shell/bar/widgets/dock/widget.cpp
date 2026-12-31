#include "shell/bar/widgets/dock/widget.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/animation/motion_service.h"
#include "render/scene/input_area.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/tooltip/tooltip_placement.h"
#include "shell/wayland/minimize_target.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "umbriel/desktop_state.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <linux/input-event-codes.h>
#include <map>

namespace {
  using pollen::desktop::ipc::dock::WorkspaceGroupContent;
  using shell::dock::Group;

  float centered(float outer, float inner) { return std::floor((outer - inner) * .5F); }

  // Bar layout owns the edge padding. Keep the raised icon clickable independently of that padding.
  class TileArea final : public InputArea {
  public:
    explicit TileArea(bool vertical) : m_vertical(vertical) {}
    Node* icon = nullptr;

  private:
    bool containsLocalPoint(float x, float y, bool includeHitOutset) const override {
      if (InputArea::containsLocalPoint(x, y, includeHitOutset)) {
        return true;
      }
      if (!includeHitOutset || !icon || icon->scale() <= 1.F) {
        return false;
      }
      // animateRun spreads neighbors by the sum of their half-growths. Keep their padding contiguous.
      const float half = icon->width() * (icon->scale() - 1.F) * .5F;
      const float main = m_vertical ? y : x;
      if (main >= -half
          && main < (m_vertical ? height() : width()) + half
          && InputArea::containsLocalPoint(m_vertical ? x : 0.F, m_vertical ? 0.F : y, true)) {
        return true;
      }
      float sx, sy;
      Node::mapToScene(this, x, y, sx, sy);
      return icon->containsScenePoint(sx, sy);
    }

    bool m_vertical;
  };

  void cancelTooltip() {
    TooltipManager::instance().onHoverChange(nullptr, static_cast<zwlr_layer_surface_v1*>(nullptr), nullptr);
  }

  ColorSpec workspaceColor(const Workspace& ws) {
    return colorSpecFromRole(
        ws.urgent         ? ColorRole::Error
            : ws.active   ? ColorRole::Primary
            : ws.occupied ? ColorRole::Secondary
                          : ColorRole::OutlineVariant
    );
  }
} // namespace

DockWidget::DockWidget(
    umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, wl_output* output,
    DockWidgetOptions options, std::string position
)
    : m_platform(platform), m_wayland(wayland), m_config(config), m_output(output), m_options(std::move(options)),
      m_position(std::move(position)), m_vertical(m_position == "left" || m_position == "right"),
      m_reverse(m_position == "bottom" || m_position == "right"),
      m_actions(platform, wayland, config, m_model, m_options, *this, output),
      m_previews(wayland, output, *this, m_model, m_actions, m_options, m_config) {
  m_actions.onOpen = [this] {
    m_previews.dismiss();
    cancelTooltip();
    resetLens();
    setAttachedPopup(PopupKind::Grab);
  };
  m_actions.onDismiss = [this] { setAttachedPopup(std::nullopt); };
  m_actions.onReorderFailed = [this] {
    m_drag.cancel();
    resetLens();
  };
}

DockWidget::~DockWidget() {
  if (m_lensAnimId) {
    m_animations->cancel(m_lensAnimId);
  }
  m_actions.dismiss();
}

void DockWidget::create() {
  setRoot(ui::node({}));
  m_tintConnection = shellAppIconColorizationChanged().connect([this] {
    m_rebuild = true;
    requestUpdate();
  });
}

shell::dock::Metrics DockWidget::measureDock(float thickness, float fraction) const {
  return shell::dock::metrics(m_options, thickness, contentScale(), fraction, barBackgroundSpec());
}

int DockWidget::inwardOutset(const BarConfig& bar) const noexcept {
  return measureDock(static_cast<float>(bar.thickness), bar.widgetBackgroundThickness).outset;
}

void DockWidget::doUpdate(Renderer&) {
  const auto generation = m_model.generation;
  const auto revision = m_model.revision;
  const auto focus = m_model.focused;
  m_model.update(m_platform, m_wayland, m_output, m_options);
  m_reveal |= focus != m_model.focused;
  if (generation != m_model.generation) {
    m_rebuild = true;
    m_drag.cancel();
    m_actions.dismiss();
    m_hover.reset();
  }
  if (m_iconState.update(m_config.config().shell.appIconSource)) {
    m_rebuild = true;
    m_art.clear();
  }
  if (m_rebuild) {
    m_previews.dismiss();
    root()->markLayoutDirty();
  } else if (revision != m_model.revision) {
    updateState();
    m_previews.refresh();
    m_actions.refresh();
    if (m_reveal || m_options.showWindowTitle || m_options.grouped()) {
      root()->markLayoutDirty();
    }
  }
}

void DockWidget::doLayout(Renderer& renderer, float width, float height) {
  const auto resolved = measureDock(m_vertical ? width : height, barBackgroundThickness());
  const bool resized = m_density != renderer.renderScale() || m_size != resolved;
  if (resized) {
    m_density = renderer.renderScale();
    m_size = resolved;
    m_art.clear();
    m_rebuild = true;
  }
  if (m_rebuild || m_textGeneration != renderer.textMetricsGeneration()) {
    m_textGeneration = renderer.textMetricsGeneration();
    build(renderer, !resized && m_strip && m_animations && MotionService::instance().enabled());
    m_rebuild = false;
  }
  arrange(renderer, std::numeric_limits<float>::max());
}

bool DockWidget::constrainMain(Renderer& renderer, float available) {
  if (available >= (m_vertical ? root()->height() : root()->width())) {
    return false;
  }
  arrange(renderer, std::max(0.F, available));
  return true;
}

void DockWidget::place(Node* node, float main, float cross) const {
  node->setPosition(m_vertical ? cross : main, m_vertical ? main : cross);
}

void DockWidget::size(auto* node, float main, float cross) const {
  node->setFrameSize(m_vertical ? cross : main, m_vertical ? main : cross);
}

void DockWidget::transition(std::vector<Item>& items, std::vector<WorkspaceGroup>& groups, Node* strip) {
  using shell::dock::SpanState;
  const auto groupKey = [](const WorkspaceGroup& group) {
    return std::pair{group.output, std::string_view(group.key)};
  };
  const auto tileKey = [](const Item& item) { return std::string_view(item.key); };
  // Resolving an icon can rebuild the strip during a slide. Keep its original clock.
  if (std::ranges::equal(groups, m_groups, {}, groupKey, groupKey)
      && std::ranges::equal(items, m_items, {}, tileKey, tileKey)) {
    if (m_progress < 1.F) {
      for (std::size_t i = 0; i < groups.size(); ++i) {
        m_groups[i].from = groups[i].from;
      }
      for (std::size_t i = 0; i < items.size(); ++i) {
        m_items[i].from = items[i].from;
      }
      if (m_exits) {
        m_strip->addChild(strip->removeChild(m_exits));
      }
    } else {
      m_exits = nullptr;
    }
    return;
  }
  bool changed = false;
  std::unique_ptr<Node> exits;
  const auto exit = [&](Entry& entry, std::initializer_list<Node*> parts) {
    changed = true;
    auto* area = entry.area;
    if (area->opacity() == 0.F) {
      return;
    }
    if (!exits) {
      exits = ui::node({});
      exits->setHitTestVisible(false);
    }
    // Keep only paint, never an input callback bound to the previous model.
    auto visual = ui::node({});
    visual->setPosition(area->x() + area->translateX(), area->y() + area->translateY());
    visual->setOpacity(area->opacity());
    for (auto* part : parts) {
      if (part) {
        visual->addChild(area->removeChild(part));
      }
    }
    exits->addChild(std::move(visual));
  };

  const auto match = [&](auto& previous, auto& current, auto key, auto remove) {
    std::map<decltype(key(previous.front())), Entry*> byKey;
    for (auto& entry : previous) {
      if (entry.area) {
        byKey.emplace(key(entry), &entry);
      }
    }
    for (auto& entry : current) {
      if (!entry.area) {
        continue;
      }
      const auto it = byKey.find(key(entry));
      if (it == byKey.end()) {
        changed = true;
        continue;
      }
      auto& old = *it->second;
      auto* area = old.area;
      entry.from =
          SpanState{m_vertical ? area->y() : area->x(), m_vertical ? area->height() : area->width(), area->opacity()};
      old.area = nullptr;
    }
    for (auto& entry : previous) {
      if (entry.area) {
        remove(entry);
      }
    }
  };
  match(groups, m_groups, groupKey, [&](WorkspaceGroup& group) { exit(group, {group.box}); });
  match(items, m_items, tileKey, [&](Item& item) { exit(item, {item.icon, item.mark, item.title}); });

  if (m_exits && m_progress < .5F) {
    if (!exits) {
      exits = ui::node({});
      exits->setHitTestVisible(false);
    }
    exits->addChild(strip->removeChild(m_exits));
  }
  m_exits = exits ? m_strip->addChild(std::move(exits)) : nullptr;
  if (!changed && m_progress == 1.F) {
    return;
  }
  m_animations->cancelForOwner(this);
  m_fromExtent = m_vertical ? strip->height() : strip->width();
  m_progress = 0.F;
  m_animations->animateSpring(
      {}, 1.F, kLayoutSpring,
      [this](float progress) {
        m_progress = progress;
        root()->markLayoutDirty();
      },
      {}, this
  );
  requestFrameTick();
  requestRedraw();
}

void DockWidget::build(Renderer& renderer, bool animate) {
  m_previews.dismiss();
  m_drag.cancel();
  m_edgeSpeed = 0;
  resetLens();
  m_reveal = true;
  auto* strip = m_strip;
  auto previous = animate ? root()->removeChild(m_view) : nullptr;
  auto items = std::move(m_items);
  auto groups = std::move(m_groups);
  while (!root()->children().empty()) {
    root()->removeChild(root()->children().back().get());
  }
  m_items.assign(m_model.tiles.size(), {});
  m_groups.assign(m_model.groups.size(), {});
  m_lens.assign(m_items.size(), {});
  m_view = root()->addChild(ui::node({.clipChildren = true}));
  m_strip = m_view->addChild(ui::node({}));
  m_separator = nullptr;
  const bool summaries = m_options.grouped() && m_options.workspaceGroupContent != WorkspaceGroupContent::Icons;
  for (std::size_t i = 0; i < m_groups.size(); ++i) {
    if (m_model.groups[i].visible) {
      addGroup(i);
    }
  }
  const auto shown = summaries ? m_model.favorites : m_items.size();
  for (std::size_t i = 0; i < shown; ++i) {
    addTile(renderer, i);
  }
  if (animate) {
    transition(items, groups, strip);
  } else {
    if (m_animations) {
      m_animations->cancelForOwner(this);
    }
    m_progress = 1.F;
    m_exits = nullptr;
  }
  m_art.finishBinding();
  if (m_model.favorites != 0
      && ((m_options.grouped() && std::ranges::any_of(m_model.groups, &Group::visible))
          || (!m_options.combineByApp && shown > m_model.favorites))) {
    m_strip->addChild(ui::box({.out = &m_separator, .fill = colorSpecFromRole(ColorRole::OutlineVariant)}));
  }
  const auto control = [&](InputArea*& out, const char* name, int direction) {
    auto button = ui::inputArea({.out = &out, .acceptedButtons = InputArea::buttonMask({BTN_LEFT})});
    auto glyph = ui::glyph(
        {.glyph = name,
         .glyphSize = std::min(Style::baseGlyphSize, m_size.cross),
         .color = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface))}
    );
    glyph->measure(renderer);
    button->addChild(std::move(glyph));
    Box* hover = nullptr;
    button->addChild(ui::box({.out = &hover, .styleRadius = m_size.cross * .5F}));
    hover->setHitTestVisible(false);
    bindItemHover(*button, *hover);
    button->setOnClick([this, direction](const auto&) {
      if (!direction) {
        m_actions.overflowMenu(*m_more);
      } else {
        resetLens();
        scroll(m_offset + static_cast<float>(direction) * std::max(m_size.pitch, m_viewport.width - m_size.pitch));
      }
    });
    root()->addChild(std::move(button));
  };
  control(m_prev, m_vertical ? "chevron-up" : "chevron-left", -1);
  control(m_next, m_vertical ? "chevron-down" : "chevron-right", 1);
  control(m_more, "apps", 0);
  updateState();
}

std::string DockWidget::tooltip(std::size_t index) const {
  if (m_drag.dragging() || m_actions.open() || !showsTooltip()) {
    return {};
  }
  const auto& tile = m_model.tiles[index];
  std::string text = m_model.title(tile);
  const auto minimized = std::ranges::count_if(tile.members, [this](std::size_t member) {
    const auto state = m_model.windows[member].minimizeState;
    return state && state->minimized;
  });
  if (minimized > 0) {
    text += '\n';
    text += tile.members.size() == 1 ? i18n::tr("common.minimized")
                                     : i18n::tr("common.minimized-count", "count", minimized);
  }
  return text;
}

void DockWidget::addTile(Renderer& renderer, std::size_t index) {
  auto& item = m_items[index];
  const auto& tile = m_model.tiles[index];
  item.key = tile.key;
  const auto generation = m_model.generation;
  const auto valid = [this, generation] { return generation == m_model.generation && !m_rebuild; };
  auto area = std::make_unique<TileArea>(m_vertical);
  item.area = area.get();
  area->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT, BTN_MIDDLE}));
  const bool preview = m_options.liveWindowPreviews && !tile.members.empty();
  if (!preview) {
    area->setTooltipProvider([this, index, valid] -> TooltipContent {
      return valid() ? TooltipContent{tooltip(index)} : TooltipContent{std::monostate{}};
    });
  }
  area->setTooltipPlacement(tooltipPlacementAwayFromEdge(m_position));
  const auto foreground = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
  area->addChild(
      ui::box({.out = &item.hover, .styleRadius = std::min(m_size.pitch, m_size.cross) * .4F, .visible = false})
  );
  item.hover->setHitTestVisible(false);
  const float inset = centered(m_size.cross, m_size.icon);
  item.icon = m_art.add(
      *area, renderer, tile, m_model, m_options, m_config.config(), m_size.icon,
      m_size.magnified && m_options.iconShadow, widgetIconColorOr(foreground), m_size.magnified ? inset : -1.F
  );
  item.icon->setHitTestVisible(false);
  area->icon = item.icon;
  area->setTooltipAnchorNode(item.icon);
  place(item.icon, centered(m_size.pitch, m_size.icon), inset);
  const float origin = m_reverse ? m_size.icon : 0.F;
  item.icon->setTransformOrigin(m_vertical ? origin : m_size.icon * .5F, m_vertical ? m_size.icon * .5F : origin);
  if (m_options.showInstanceCount && tile.members.size() > 1) {
    // Rasterize the count once at peak zoom, then only downscale it with the icon.
    const float peak = m_size.magnified ? m_options.magnificationScale : 1.F;
    const float badgeSize = std::min(m_size.icon, std::clamp(m_size.icon * .36F, 11.F, 20.F)) * peak;
    auto label = ui::label(
        {.text = std::to_string(tile.members.size()),
         .font = {.size = badgeSize * .76F, .weight = FontWeight::Bold},
         .color = colorSpecFromRole(ColorRole::OnPrimary),
         .maxWidth = m_size.icon * peak,
         .baselineMode = LabelBaselineMode::InkCentered}
    );
    label->measure(renderer);
    const float width = std::min(m_size.icon * peak, std::max(badgeSize, label->width() + 4 * peak));
    auto badge = ui::box(
        {.fill = colorSpecFromRole(ColorRole::Primary),
         .styleRadius = badgeSize / 2,
         .width = width,
         .height = badgeSize}
    );
    badge->setPosition(m_size.icon - width, 0);
    badge->setTransformOrigin(width, 0);
    badge->setScale(1.F / peak);
    label->setPosition(centered(width, label->width()), centered(badgeSize, label->height()));
    badge->addChild(std::move(label));
    item.icon->addChild(std::move(badge));
  }
  if (!tile.members.empty()) {
    area->addChild(ui::box({.out = &item.mark, .styleRadius = 2.F}));
    item.mark->setHitTestVisible(false);
  }
  if (m_options.showWindowTitle && !m_vertical && !m_options.grouped()) {
    area->addChild(
        ui::label(
            {.out = &item.title,
             .font = labelFont().sized(std::min(Style::fontSizeCaption * fontScale(), m_size.cross * .6F)),
             .color = foreground,
             .maxLines = 1,
             .ellipsize = TextEllipsize::End}
        )
    );
    item.title->setHitTestVisible(false);
  }
  const auto hover = [this, index, valid, foreground] {
    if (!valid()) {
      return;
    }
    const auto& view = m_items[index];
    view.hover->setVisible(view.area->pressed() || (view.area->hovered() && !canMagnify()));
    view.hover->setFill(interactionOverlay(foreground, view.area->pressed() ? Interaction::Press : Interaction::Hover));
    requestRedraw();
  };
  area->setOnEnter([this, index, valid, hover, preview](const auto& data) {
    if (valid()) {
      hover();
      point(index, data.localX, data.localY);
      if (preview && !m_actions.open() && !m_drag.dragging() && !m_items[index].area->pressed()) {
        m_previews.enter(index, *m_items[index].area);
      } else {
        m_previews.dismiss();
      }
    }
  });
  area->setOnLeave([this, index, hover] {
    m_previews.leave(index);
    hover();
    if (m_hover == index) {
      m_hover.reset();
      animateLens();
    }
  });
  area->setOnMotion([this, index, valid](const auto& data) {
    if (valid()) {
      point(index, data.localX, data.localY);
    }
  });
  area->setOnPress([this, index, valid, hover](const InputArea::PointerData& data) {
    if (!valid()) {
      return;
    }
    hover();
    if (data.pressed && !m_drag.dragging()) {
      m_previews.dismiss();
      m_drag.cancel();
      if (data.button == BTN_LEFT && index < m_model.favorites && m_model.favorites > 1) {
        m_drag.press(index, m_pointer);
      }
    } else if (!data.pressed && data.button == BTN_LEFT && m_drag.owns(index)) {
      if (!m_drag.dragging()) {
        m_drag.finish(false);
        return;
      }
      const bool inside =
          m_view->containsScenePoint(data.sceneX, data.sceneY) && root()->containsScenePoint(data.sceneX, data.sceneY);
      m_drag.finish(inside && m_drag.source != m_drag.target && m_actions.reorder(m_drag.source, m_drag.target));
      m_edgeSpeed = 0;
      resetLens();
    }
  });
  area->setOnCancel([this, index, hover] {
    hover();
    if (m_drag.owns(index)) {
      m_drag.cancel();
      m_edgeSpeed = 0;
      resetLens();
    }
  });
  area->setOnClick([this, index, valid](const InputArea::PointerData& data) {
    if (!valid() || m_drag.suppressClick()) {
      return;
    }
    if (data.button == BTN_LEFT) {
      m_actions.activate(index);
    } else if (data.button == BTN_MIDDLE) {
      m_actions.close(index);
    } else if (data.button == BTN_RIGHT) {
      m_actions.menu(index, *m_items[index].area);
    }
  });
  m_strip->addChild(std::move(area));
}

void DockWidget::addGroup(std::size_t index) {
  const auto& group = m_model.groups[index];
  auto& view = m_groups[index];
  view.key = group.workspace.id;
  view.output = group.output;
  auto area = ui::inputArea(
      {.out = &view.area,
       .acceptedButtons = InputArea::buttonMask({BTN_LEFT}),
       .tooltip = group.workspace.name,
       .onClick = [this, index, generation = m_model.generation](const auto&) {
         if (m_model.generation == generation) {
           activateWorkspace(index);
         }
       }}
  );
  const float radius = m_size.cross * .5F;
  const auto fill = m_options.workspaceGroupCapsule ? colorSpecFromRole(ColorRole::SurfaceContainer) : clearColorSpec();
  auto box = ui::box({.out = &view.box, .fill = fill, .styleRadius = radius});
  box->setHitTestVisible(false);
  view.header.build(*box, *this, m_options, m_size, m_vertical);
  if (m_options.workspaceGroupContent == WorkspaceGroupContent::Dots && group.count) {
    view.dots = box->addChild(ui::node({}));
    const float dot = std::min(4 * contentScale(), m_size.cross * .3F);
    for (std::size_t i = 0; i < group.count; ++i) {
      auto mark = ui::box(
          {.fill = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .styleRadius = dot * .5F,
           .width = dot,
           .height = dot}
      );
      view.dots->addChild(std::move(mark));
    }
  }
  area->addChild(std::move(box));
  area->addChild(ui::box({.out = &view.hover, .styleRadius = radius}));
  view.hover->setHitTestVisible(false);
  bindItemHover(*area, *view.hover);
  m_strip->addChild(std::move(area));
}

void DockWidget::updateState() {
  for (std::size_t i = 0; i < m_groups.size(); ++i) {
    if (auto* box = m_groups[i].box) {
      const auto& ws = m_model.groups[i].workspace;
      auto& view = m_groups[i];
      view.area->setTooltip(ws.name);
      const auto color = workspaceColor(ws);
      view.header.update(
          m_model.groups[i], m_options, widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)), color
      );
      if (m_options.workspaceGroupCapsule) {
        box->setBorder(color, ws.active ? shell::dock::kActiveGroupBorder : 1.F);
      }
    }
  }
  for (std::size_t i = 0; i < m_items.size(); ++i) {
    const auto& item = m_items[i];
    if (!item.area) {
      continue;
    }
    const auto& tile = m_model.tiles[i];
    if (item.mark) {
      const float length = tile.allMinimized ? 9.F : tile.active ? 5.F : 3.F;
      const auto [thickness, inset] = shell::dock::mark(m_size, m_options.grouped());
      size(item.mark, length, thickness);
      place(item.mark, centered(m_size.pitch, length), m_reverse ? m_size.cross - thickness - inset : inset);
      item.mark->setFill(colorSpecFromRole(tile.active ? ColorRole::Primary : ColorRole::OnSurfaceVariant));
    }
    if (item.title) {
      item.title->setText(m_model.title(tile));
    }
    if (item.area->hovered()) {
      item.area->requestTooltipRefresh();
    }
  }
  requestRedraw();
}

void DockWidget::arrange(Renderer& renderer, float available) {
  const float pitch = m_size.pitch;
  const float cross = m_size.cross;
  const float gap = Style::spaceXs * contentScale();
  const auto layout = [&](const Entry& entry, float start, float length) {
    const auto span = shell::dock::interpolateSpan(entry.from, {start, length, 1.F}, m_progress);
    place(entry.area, span.start, 0);
    size(entry.area, span.length, cross);
    entry.area->setOpacity(span.opacity);
    entry.area->setHitTestVisible(span.opacity > 0.F);
    return span;
  };
  float cursor = 0;
  const auto run = [&](std::size_t first, std::size_t end) {
    if (first == end) {
      return;
    }
    float title = 0;
    if (m_items[first].title) {
      const float fixed = m_separator ? gap * 2 + 1 : 0;
      title = std::min(100 * contentScale(), (available - fixed) / static_cast<float>(m_items.size()) - pitch);
      if (title < 24) {
        title = 0;
      }
    }
    for (auto i = first; i < end; ++i) {
      const auto& item = m_items[i];
      const auto span = layout(item, cursor, pitch + title);
      m_lens[i].center = span.start + pitch * .5F;
      size(item.hover, span.length, cross);
      if (item.title) {
        item.title->setVisible(title > 0);
        if (title > 0) {
          item.title->setMaxWidth(title - gap);
          item.title->measure(renderer);
          item.title->setPosition(pitch, centered(cross, item.title->height()));
        }
      }
      cursor += pitch + title;
    }
  };
  const auto pins = m_model.favorites;
  if (m_separator || m_options.grouped()) {
    run(0, pins);
    if (m_separator) {
      place(m_separator, cursor + gap, std::round(cross * .2F));
      size(m_separator, 1.F, std::round(cross * .6F));
      cursor += gap * 2 + 1;
    }
  }
  if (m_options.grouped()) {
    for (std::size_t i = 0; i < m_groups.size(); ++i) {
      const auto& view = m_groups[i];
      if (!view.area) {
        continue;
      }
      if (cursor > 0) {
        cursor += gap;
      }
      const auto start = cursor;
      const auto header = view.header.layout(renderer, *this, m_options, m_size, m_vertical, gap);
      cursor += header.length;
      if (view.dots) {
        place(view.dots, header.length - header.overhang, 0);
        float length = 0;
        for (const auto& child : view.dots->children()) {
          const float dot = child->width();
          place(child.get(), length + dot * .5F, centered(cross, dot));
          length += dot * 2;
        }
        size(view.dots, length, cross);
        cursor += length;
      }
      const auto& group = m_model.groups[i];
      if (m_options.workspaceGroupContent == WorkspaceGroupContent::Icons) {
        const float inset = m_size.magnified && group.first != group.end ? std::max(gap, m_size.pad) : 0;
        if (header.length == 0 || header.overhang > 0 || m_options.workspaceLabelBadge) {
          cursor += inset;
        }
        run(group.first, group.end);
        cursor += inset;
      }
      cursor = std::max(cursor, start + header.overhang + cross);
      const auto span = layout(view, start, cursor - start);
      size(view.hover, span.length, cross);
      place(view.box, header.overhang, 0);
      size(view.box, std::max(0.F, span.length - header.overhang), cross);
    }
  } else {
    run(m_separator ? pins : 0, m_items.size());
  }
  if (m_exits) {
    if (m_progress >= .5F) {
      m_strip->removeChild(m_exits);
      m_exits = nullptr;
    } else {
      const auto fade = shell::dock::interpolateSpan(shell::dock::SpanState{0, 0, 1}, {0, 0, 0}, 2.F * m_progress);
      m_exits->setOpacity(fade.opacity);
    }
  }
  cursor = std::lerp(m_fromExtent, cursor, m_progress);
  m_viewport = shell::dock::viewport(cursor, available, pitch);
  const auto [width, button, collapsed, limit] = m_viewport;
  const float main = width + button * 2;
  root()->setVisible(main > 0);
  root()->setParticipatesInLayout(main > 0);
  size(root(), main, cross);
  const auto extra = static_cast<float>(m_size.outset);
  place(m_view, button, m_reverse ? -extra : 0);
  size(m_view, width, cross + extra);
  m_view->setClipChildren(limit > 0);
  m_view->setVisible(!collapsed);
  size(m_strip, cursor, cross);
  const auto control = [&](InputArea* area, float at, float extent) {
    area->setVisible(extent > 0);
    if (extent <= 0) {
      return;
    }
    size(area, extent, cross);
    place(area, at, 0);
    auto* glyph = area->children().front().get();
    glyph->setPosition(centered(area->width(), glyph->width()), centered(area->height(), glyph->height()));
    size(static_cast<Box*>(area->children().back().get()), extent, cross);
    area->setClipChildren(true);
  };
  control(m_prev, 0, button);
  control(m_next, width + button, button);
  control(m_more, 0, collapsed ? width : 0);
  // Natural measurement precedes the lane constraint. Don't discard the scroll position in between.
  if (limit > 0) {
    scroll(m_offset);
    if (m_reveal) {
      revealActive();
    }
    m_reveal &= m_progress < 1.F;
  } else {
    place(m_strip, 0, m_reverse ? extra : 0);
  }
  if ((m_lensAnimId || m_hover) && (!canMagnify() || barPointerSuppressed())) {
    resetLens();
  }
}

void DockWidget::scroll(float offset) {
  m_offset = std::clamp(offset, 0.F, m_viewport.limit);
  place(m_strip, -m_offset, m_reverse ? static_cast<float>(m_size.outset) : 0.F);
  m_prev->setEnabled(m_offset > 0);
  m_next->setEnabled(m_offset < m_viewport.limit);
  m_prev->setOpacity(m_prev->enabled() ? 1.F : .4F);
  m_next->setOpacity(m_next->enabled() ? 1.F : .4F);
  requestRedraw();
}

void DockWidget::revealActive() {
  const auto reveal = [this](const Node& node) {
    const float start = m_vertical ? node.y() : node.x();
    const float end = start + (m_vertical ? node.height() : node.width());
    if (start < m_offset) {
      scroll(start);
    } else if (end > m_offset + m_viewport.width) {
      scroll(std::min(start, end - m_viewport.width));
    }
  };
  for (auto i = m_items.size(); i > 0; --i) {
    if (m_items[i - 1].area && m_model.tiles[i - 1].active) {
      // Reveal the label too when the entire workspace fits beside the scroll buttons.
      for (std::size_t j = 0; j < m_groups.size(); ++j) {
        const auto& group = m_model.groups[j];
        const auto* area = m_groups[j].area;
        if (i - 1 >= group.first
            && i - 1 < group.end
            && area
            && (m_vertical ? area->height() : area->width()) <= m_viewport.width) {
          reveal(*area);
          return;
        }
      }
      reveal(*m_items[i - 1].area);
      return;
    }
  }
  for (std::size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].area && m_model.groups[i].workspace.active && m_model.groups[i].output == m_output) {
      reveal(*m_groups[i].area);
      return;
    }
  }
}

void DockWidget::activateWorkspace(std::size_t index) {
  const auto& group = m_model.groups[index];
  if (m_wayland.outputs().find(group.output)) {
    m_reveal = true;
    m_platform.activateWorkspace(group.output, group.workspace);
  }
}

void DockWidget::cycleAdjacent(int direction) {
  auto* const host = m_options.showAllOutputs ? m_platform.preferredInteractiveOutput() : m_output;
  if (auto next = m_model.adjacent(direction, m_options, host)) {
    if (m_options.grouped()) {
      activateWorkspace(*next);
    } else {
      m_actions.activate(*next, false);
    }
  }
}

bool DockWidget::canMagnify() const {
  return m_size.magnified
      && m_options.magnificationScale > 1.F
      && barOverflowAllowed()
      && MotionService::instance().enabled();
}

void DockWidget::point(std::size_t index, float localX, float localY) {
  const auto* area = m_items[index].area;
  const float main = m_vertical ? area->y() + area->translateY() + localY : area->x() + area->translateX() + localX;
  m_pointer = main;
  if (m_drag.owns(index)) {
    moveDrag(main);
    if (m_drag.dragging()) {
      return;
    }
  }
  if (canMagnify() && !m_actions.open()) {
    m_hover = index;
    animateLens();
  }
}

void DockWidget::moveDrag(float main) {
  const bool wasDragging = m_drag.dragging();
  m_drag.move(main, contentScale(), std::span(m_lens).first(m_model.favorites));
  if (!m_drag.dragging()) {
    return;
  }
  if (!wasDragging) {
    cancelTooltip();
  }
  resetLens();
  m_edgeSpeed = 0;
  if (m_viewport.limit > 0) {
    const float local = main - m_offset;
    m_edgeSpeed = local < 12 && m_offset > 0                                                                    ? -.4F
        : local > m_viewport.width - 12 && m_offset < m_viewport.limit && m_drag.target + 1 < m_model.favorites ? .4F
                                                                                                                : 0;
    if (m_edgeSpeed != 0) {
      requestFrameTick();
    }
  }
}

void DockWidget::animateLens() {
  if (m_rebuild || m_lensAnimId) {
    return;
  }
  if (!m_animations) {
    applyTransforms(SpringStep::snap());
    return;
  }
  m_lensAnimId = m_animations->animateSprings(
      kControlSpring,
      [this](const SpringStep& step) {
        if (m_rebuild) {
          return true;
        }
        if (step.snapping() || !canMagnify() || barPointerSuppressed()) {
          m_hover.reset();
          return applyTransforms(SpringStep::snap());
        }
        return applyTransforms(step);
      },
      [this] { m_lensAnimId = 0; }, m_strip
  );
  requestFrameTick();
}

void DockWidget::resetLens() {
  if (m_lensAnimId) {
    m_animations->cancel(m_lensAnimId);
    m_lensAnimId = 0;
  }
  m_hover.reset();
  if (!m_rebuild && m_strip) {
    applyTransforms(SpringStep::snap());
  }
}

void DockWidget::onFrameTick(float deltaMs) {
  if (!m_rebuild && needsFrameTick()) {
    const float before = m_offset;
    scroll(m_offset + deltaMs * m_edgeSpeed);
    m_pointer += m_offset - before;
    moveDrag(m_pointer);
  }
}

bool DockWidget::applyTransforms(const SpringStep& step) {
  bool moving = false;
  const auto run = [&](std::size_t start, std::size_t end) {
    if (start == end) {
      return;
    }
    const bool active = m_hover && *m_hover >= start && *m_hover < end;
    moving |= shell::dock::animateRun(
        std::span(m_lens).subspan(start, end - start), m_size, active ? std::optional{m_pointer} : std::nullopt,
        m_options.magnificationScale, step
    );
  };
  const auto pins = m_model.favorites;
  if (m_options.grouped()) {
    run(0, pins);
    if (m_options.workspaceGroupContent == WorkspaceGroupContent::Icons) {
      for (const auto& group : m_model.groups) {
        run(group.first, group.end);
      }
    }
  } else if (m_separator) {
    run(0, pins);
    run(pins, m_items.size());
  } else {
    run(0, m_items.size());
  }
  for (std::size_t i = 0; i < m_items.size(); ++i) {
    const auto& item = m_items[i];
    if (!item.area) {
      continue;
    }
    const auto& lens = m_lens[i];
    const float shift = i < pins ? m_drag.shift(i, std::span(m_lens).first(pins)) : 0;
    const float translation = lens.shift + shift;
    item.area->setTranslate(m_vertical ? 0.F : translation, m_vertical ? translation : 0.F);
    item.area->setZIndex(m_drag.dragging() && i == m_drag.source ? 200 : static_cast<int>(lens.zoom.value * 50));
    item.icon->setScale(static_cast<float>(lens.zoom.value));
  }
  if (m_hover) {
    TooltipManager::instance().syncAnchor(m_items[*m_hover].area);
  }
  requestRedraw();
  return !moving;
}

void DockWidget::appendOverflowInput(std::vector<InputRect>& rects) const {
  if (m_rebuild
      || !m_view
      || !m_size.magnified
      || !m_view->visible()
      || !barOverflowAllowed()
      || nonInteractive()
      || barPointerSuppressed()) {
    return;
  }
  for (const auto& item : m_items) {
    if (!item.icon || item.icon->scale() <= 1) {
      continue;
    }
    const auto icon = shell::dock::visibleIconBounds(*item.icon);
    if (icon.width > 0 && icon.height > 0) {
      rects.push_back(icon);
    }
  }
}

void DockWidget::appendMinimizeTargets(MinimizeTargets& targets) const {
  if (m_rebuild || !m_view || !m_view->visible()) {
    return;
  }
  // A separate running icon takes precedence over its pin. Keep the first
  // visible representation when the same window appears twice on this bar.
  for (auto i = m_items.size(); i-- > 0;) {
    const auto* node = m_items[i].icon;
    const auto& tile = m_model.tiles[i];
    if (!node || tile.members.empty()) {
      continue;
    }
    const auto icon = shell::dock::visibleIconBounds(*node);
    if (icon.width <= 0 || icon.height <= 0) {
      continue;
    }
    for (const auto member : tile.members) {
      const auto& window = m_model.windows[member];
      if (m_model.windowOutputs[member] != m_output) {
        continue;
      }
      targets.add(
          window.windowId,
          {window.appId, window.title, window.windowId == m_model.focused,
           window.minimizeState && window.minimizeState->minimized},
          icon
      );
    }
  }
}
