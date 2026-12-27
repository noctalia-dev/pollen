#include "app/tab_strip.h"

#include "app/pointer_dispatch.h"
#include "app/tab_commands.h"
#include "app/workspace_layout.h"
#include "config/settings.h"
#include "i18n/i18n.h"
#include "platform/desktop_integration.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <linux/input-event-codes.h>
#include <wayland-client-protocol.h>

namespace {
  // A tab being dragged fades in the strip while its copy follows the pointer.
  constexpr float kDraggedTabOpacity = 0.4F;
  constexpr float kTabGhostOpacity = 0.92F;
  // Round close chip: tight around the glyph so the tab keeps no unused padding around it.
  constexpr float kTabCloseSize = 16.0F;
  // Below this a dropped tab opens in a new window rather than moving within the strip.
  constexpr float kTabDetachY = kTabStripHeight + kNavigationToolbarHeight - Style::spaceXs;
  // Width of the zone at each end of the tab bar that scrolls it while a tab is dragged or the pointer rests there,
  // and the fastest step.
  constexpr float kTabEdgeZone = 48.0F;
  constexpr float kTabEdgeStep = 14.0F;
  // The pointer rests this long near an end before the bar scrolls, so clicking an outer tab does not move it away.
  constexpr std::chrono::milliseconds kTabHoverDwellDelay{300};

  // Only the focused pane's tab carries the primary selection tint.
  Button::ButtonPalette tabPalette(bool unfocused) {
    auto palette = Button::defaultPalette(ButtonVariant::Ghost);
    if (unfocused) {
      const auto fill = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
      palette.selected =
          Button::ButtonStateColors{.bg = fill, .border = fill, .label = colorSpecFromRole(ColorRole::OnSurface)};
    }
    return palette;
  }
} // namespace

TabStrip::TabStrip(
    TabStripHost& host, TabCommands& commands, luciole::TabWorkspace& model, const luciole::BrowserSettings& settings,
    luciole::WindowId window, luciole::WindowSurface& surface, InputDispatcher& dispatcher
)
    : m_host(host), m_commands(commands), m_model(model), m_settings(settings), m_window(window), m_surface(surface),
      m_dispatcher(dispatcher) {}

void TabStrip::build(Node& root) {
  m_root = &root;
  auto ghost = ui::row(
      {.out = &m_ghost,
       .align = FlexAlign::Center,
       .paddingH = Style::spaceSm,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainerHighest),
       .radius = Style::radiusMd,
       .border = colorSpecFromRole(ColorRole::OutlineVariant),
       .opacity = kTabGhostOpacity,
       .visible = false,
       .participatesInLayout = false},
      ui::label(
          {.out = &m_ghostLabel,
           .color = colorSpecFromRole(ColorRole::OnSurface),
           .maxLines = 1,
           .textAlign = TextAlign::Center,
           .ellipsize = TextEllipsize::End,
           .flexGrow = 1}
      )
  );
  ghost->setZIndex(60);
  m_root->addChild(std::move(ghost));
  auto marker = ui::box({.out = &m_dropMarker, .fill = colorSpecFromRole(ColorRole::Primary), .visible = false});
  marker->setParticipatesInLayout(false);
  marker->setRadius(1.5F);
  // Under the copy, which usually covers the gap: the marker shows above and below it.
  marker->setZIndex(55);
  m_root->addChild(std::move(marker));
}

void TabStrip::rebuild(const luciole::TabWindow& window, bool overlay, bool holdsPointer) {
  const bool paneTabs = window.hasPaneTabs() && !overlay;
  const bool decorated = !m_surface.serverDecorated() && !m_surface.fullscreen();
  m_refresh |= paneTabs != m_paneTabs || decorated != m_decorated;
  m_paneTabs = paneTabs;
  m_decorated = decorated;
  const luciole::TabPane emptyPane;
  rebuildBar(m_bars[0], paneTabs ? window.panes[0] : window.activePane(), holdsPointer);
  rebuildBar(m_bars[1], paneTabs ? window.panes[1] : emptyPane, holdsPointer);
  m_visible = decorated || (!paneTabs && m_bars[0].scroll);
  if (m_strip && !m_refresh) {
    m_strip->setVisible(m_visible);
    m_splitButton->setVisible(paneTabs || m_bars[0].scroll);
    return;
  }
  m_refresh = false;
  if (m_strip) {
    auto removed = m_root->removeChild(m_strip);
  }
  const auto windowId = m_window;
  auto actions = ui::row(
      {.out = &m_actions, .align = FlexAlign::Center, .gap = Style::spaceXs},
      ui::button(
          {.out = &m_splitButton,
           .glyph = "layout-columns",
           .glyphSize = Style::baseGlyphSize,
           .controlHeight = Style::controlHeightSm,
           .selected = m_model.other(m_window).has_value(),
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("app.toolbar.split-view"), luciole::KeybindCommand::SplitView),
           .onClick = [this, windowId] {
             m_commands.defer(windowId, m_model.windows().at(windowId).active, WorkspaceCommand::Split);
           }}
      )
  );
  if (decorated) {
    actions->addChild(
        ui::button(
            {.glyph = "minus",
             .glyphSize = Style::baseGlyphSize,
             .controlHeight = Style::controlHeightSm,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("app.window.minimize"),
             .onClick = [this] { m_surface.minimize(); }}
        )
    );
    actions->addChild(
        ui::button(
            {.glyph = "square",
             .glyphSize = Style::baseGlyphSize,
             .controlHeight = Style::controlHeightSm,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("app.window.toggle-maximized"),
             .onClick = [this] { m_surface.toggleMaximized(); }}
        )
    );
    actions->addChild(
        ui::button(
            {.glyph = "x",
             .glyphSize = Style::baseGlyphSize,
             .controlHeight = Style::controlHeightSm,
             .variant = ButtonVariant::Ghost,
             .tooltip = luciole::shortcutTooltip(i18n::tr("app.window.close"), luciole::KeybindCommand::CloseWindow),
             .onClick = [this] { m_surface.close(); }}
        )
    );
  }
  auto strip = ui::row(
      {.out = &m_strip,
       .align = FlexAlign::Center,
       .paddingH = kWorkspaceInset,
       .height = kTabStripHeight,
       .participatesInLayout = false},
      std::move(actions)
  );
  m_splitButton->setVisible(paneTabs || m_bars[0].scroll);
  strip->setJustify(FlexJustify::End);
  strip->setVisible(m_visible);
  strip->setZIndex(50);
  m_root->addChild(std::move(strip));
}

void TabStrip::rebuildBar(TabBar& bar, const luciole::TabPane& pane, bool holdsPointer) {
  std::vector<std::pair<luciole::TabId, std::string>> labels;
  if (m_showTabs && (pane.tabs.size() > 1 || (pane.selected && m_settings.alwaysShowTabBar))) {
    for (auto id : pane.tabs) {
      labels.emplace_back(id, m_host.tabTitle(id));
    }
  }
  if (!m_refresh && labels == bar.labels) {
    return;
  }
  const float scrollOffset = bar.scroll ? bar.scroll->scrollOffset() : 0.0F;
  if (bar.scroll) {
    if (holdsPointer && m_dispatcher.pointerCaptured()) {
      m_dispatcher.cancelPointerCapture();
    }
    cancelHoverScroll();
    auto removed = m_root->removeChild(bar.scroll);
  }
  bar = {};
  if (labels.empty()) {
    return;
  }
  bar.labels = std::move(labels);
  auto scroll = ui::scrollView(
      {.out = &bar.scroll,
       .orientation = ScrollOrientation::Horizontal,
       .scrollbarVisible = false,
       .viewportPaddingH = 0.0F,
       .viewportPaddingV = 0.0F,
       .fillWidth = true,
       .fillHeight = true,
       .participatesInLayout = false}
  );
  scroll->setZIndex(m_paneTabs ? 20 : 51);
  auto tabs = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs, .height = kTabStripHeight});
  scroll->content()->setDirection(FlexDirection::Horizontal);
  scroll->content()->setJustify(m_settings.centerTabs ? FlexJustify::Center : FlexJustify::Start);
  const auto windowId = m_window;
  for (const auto& [id, label] : bar.labels) {
    Button* button = nullptr;
    auto tab = ui::button(
        {.out = &button,
         .text = label,
         .controlHeight = Style::controlHeightSm,
         .contentAlign = ButtonContentAlign::Start,
         .variant = ButtonVariant::Ghost,
         .minWidth = 96.0F,
         .maxWidth = 200.0F,
         .paddingV = 0.0F,
         // Equal margin above, below, and right of the round close chip, so it sits concentric with the tab corner.
         .paddingRight =
             Style::closeButtonsEnabled() ? (Style::controlHeightSm - kTabCloseSize) / 2.0F : Style::spaceMd,
         .paddingLeft = Style::spaceMd,
         .gap = Style::spaceXs,
         .onClick = [this, windowId, id] { m_host.selectTab(windowId, id); },
         .configure =
             [](Button& actionButton) {
               actionButton.label()->setUseMarkup(false);
               actionButton.label()->setFlexGrow(1);
               actionButton.label()->setTextAlign(TextAlign::Center);
             }}
    );
    bar.buttons.emplace_back(id, button);
    Button* close = nullptr;
    tab->addChild(
        ui::button(
            {.out = &close,
             .glyph = "x",
             .glyphSize = Style::baseGlyphSize,
             .controlHeight = kTabCloseSize,
             .variant = ButtonVariant::Ghost,
             .tooltip = i18n::tr("app.tab.close-tooltip"),
             .followsCloseButtons = true,
             .minWidth = kTabCloseSize,
             .maxWidth = kTabCloseSize,
             .padding = 0.0F,
             .radius = kTabCloseSize / 2.0F,
             .onClick = [this, windowId, id] { m_commands.defer(windowId, id, WorkspaceCommand::Close); },
             .configure = [](Button& actionButton) { actionButton.setZIndex(2); }}
        )
    );
    bar.closeButtons.emplace(id, close);
    tabs->addChild(std::move(tab));
  }
  tabs->addChild(
      ui::button(
          {.out = &bar.newTabButton,
           .glyph = "plus",
           .glyphSize = Style::baseGlyphSize,
           .controlHeight = Style::controlHeightSm,
           .variant = ButtonVariant::Ghost,
           .tooltip = luciole::shortcutTooltip(i18n::tr("app.tab.new-tooltip"), luciole::KeybindCommand::NewTab),
           .onClick = [this, windowId, &bar] {
             m_commands.defer(windowId, m_model.layout(bar.selected).active, WorkspaceCommand::NewTab);
           }}
      )
  );
  scroll->content()->addChild(std::move(tabs));
  scroll->requestScrollToOffset(scrollOffset);
  m_root->addChild(std::move(scroll));
}

void TabStrip::layout(Renderer& renderer, const luciole::TabWindow& window, bool filesDragged) {
  const auto width = static_cast<float>(m_surface.width());
  m_strip->arrange(renderer, {0, 0, width, kTabStripHeight});
  for (std::size_t i = 0; i < m_bars.size(); ++i) {
    auto& bar = m_bars[i];
    if (!bar.scroll) {
      continue;
    }
    const auto& pane = m_paneTabs ? window.panes[i] : window.activePane();
    LayoutRect bounds{};
    if (m_paneTabs) {
      bounds = m_host.paneTabBounds(pane.selected);
    } else {
      const auto actions = m_actions->width();
      const auto room = width - 2 * kWorkspaceInset - Style::spaceXs - actions;
      // Mirror the trailing buttons while the tabs fit centered, then give them the spare room.
      const float lead = m_settings.centerTabs
          ? std::clamp(room - bar.scroll->content()->measure(renderer, {}).width, 0.0F, actions + Style::spaceXs)
          : 0.0F;
      bounds = {kWorkspaceInset + lead, 0, room - lead, kTabStripHeight};
    }
    const auto unfocused = pane.selected == window.activePane().selected ? luciole::TabId{0} : pane.selected;
    for (const auto& [tab, button] : bar.buttons) {
      const bool selected = tab == pane.selected
          || (filesDragged
              && bar.scroll->containsScenePoint(m_pointerX, m_pointerY)
              && button->containsScenePoint(m_pointerX, m_pointerY));
      button->setSelected(selected);
      if ((tab == unfocused) != (tab == bar.unfocused)) {
        button->setCustomPalette(tabPalette(tab == unfocused));
      }
      button->setMaxWidth(std::min(200.0F, bounds.width));
      if (tab == pane.selected && (bar.selected != tab || bar.revealedWidth != bounds.width)) {
        const bool includePlus = tab == pane.tabs.back()
            && button->measure(renderer, {}).width + Style::spaceXs + Style::controlHeightSm <= bounds.width;
        bar.scroll->requestScrollIntoView(includePlus ? bar.newTabButton : button);
        bar.selected = tab;
        bar.revealedWidth = bounds.width;
      }
    }
    bar.unfocused = unfocused;
    bar.scroll->arrange(renderer, bounds);
  }
  layoutDrag(renderer);
}

void TabStrip::setSplit(bool split) { m_splitButton->setSelected(split); }

void TabStrip::setPointer(float x, float y) {
  m_pointerX = x;
  m_pointerY = y;
}

bool TabStrip::contains(float x, float y) const {
  return barAt(x, y) || (m_strip && m_strip->visible() && m_strip->containsScenePoint(x, y));
}

bool TabStrip::gesturePointer(const PointerEvent& event) {
  return movePointer(event) || dragPointer(event, static_cast<float>(event.sx), static_cast<float>(event.sy));
}

bool TabStrip::cancelGesture() {
  if (m_move.pending()) {
    m_move.cancel();
    return true;
  }
  if (!m_pressedTab) {
    return false;
  }
  m_pressedTab.reset();
  m_dragging = false;
  m_surface.requestLayout();
  return true;
}

void TabStrip::pointer(const PointerEvent& event, float x, float y) {
  const auto* bar = barAt(x, y);
  const bool inTitle = m_strip && m_strip->visible() && m_strip->containsScenePoint(x, y);
  if (event.type == PointerEvent::Type::Button && event.pressed) {
    cancelHoverScroll();
  }
  if (event.type == PointerEvent::Type::Axis && bar && bar->scroll->scrollable()) {
    cancelHoverScroll();
    if (event.axis == WL_POINTER_AXIS_VERTICAL_SCROLL) {
      auto horizontal = event;
      horizontal.axis = WL_POINTER_AXIS_HORIZONTAL_SCROLL;
      dispatchPointerEvent(m_dispatcher, horizontal);
      return;
    }
  }
  if (event.type == PointerEvent::Type::Enter || event.type == PointerEvent::Type::Motion) {
    updateHoverScroll();
  }
  bool child = bar && bar->newTabButton->containsScenePoint(x, y);
  if (bar && event.type == PointerEvent::Type::Button && event.pressed) {
    for (const auto& [tab, button] : bar->buttons) {
      if (!button->containsScenePoint(x, y)) {
        continue;
      }
      child = true;
      const auto* close = bar->closeButtons.at(tab);
      if (event.button != BTN_MIDDLE && close->visible() && close->containsScenePoint(x, y)) {
        break;
      }
      if (event.button == BTN_MIDDLE) {
        m_commands.defer(m_window, tab, WorkspaceCommand::Close);
        return;
      }
      if (event.button == BTN_RIGHT) {
        m_commands.showTabMenu(m_window, tab, x, y);
        return;
      }
      if (event.button == BTN_LEFT) {
        m_pressedTab = tab;
        m_pressX = x;
        m_pressY = y;
        float bx = 0.0F;
        float by = 0.0F;
        Node::absolutePosition(button, bx, by);
        m_grabX = x - bx;
        m_grabY = y - by;
        return;
      }
    }
  }
  if (inTitle
      && event.type == PointerEvent::Type::Button
      && event.pressed
      && (event.button == BTN_LEFT || event.button == BTN_RIGHT)) {
    for (const auto& node : m_actions->children()) {
      child |= node->visible() && node->containsScenePoint(x, y);
    }
    // The empty strip works as a title bar, as browsers' tab strips do: double-click toggles maximized and a right
    // click opens the compositor's window menu. A compositor that decorates the window may still draw no title bar.
    const bool titlebar = !child && !m_surface.fullscreen();
    if (titlebar && event.button == BTN_RIGHT) {
      m_surface.showWindowMenu(event.serial, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
      return;
    }
    if (!child && event.button == BTN_LEFT) {
      if (titlebar && m_move.doubleClick(event.time, x, y)) {
        m_surface.toggleMaximized();
        return;
      }
      m_move.press(event.serial, x, y);
      return;
    }
  }
  dispatchPointerEvent(m_dispatcher, event);
}

bool TabStrip::movePointer(const PointerEvent& event) {
  if (!m_move.pending()) {
    return false;
  }
  if (event.type == PointerEvent::Type::Motion) {
    if (const auto serial = m_move.motion(static_cast<float>(event.sx), static_cast<float>(event.sy))) {
      m_surface.beginMove(*serial);
    }
    return true;
  }
  if (event.type == PointerEvent::Type::Button || event.type == PointerEvent::Type::Leave) {
    m_move.cancel();
    // The press never reached the strip's controls, so neither does its release.
    return event.type == PointerEvent::Type::Button && !event.pressed;
  }
  return false;
}

bool TabStrip::dragPointer(const PointerEvent& event, float x, float y) {
  if (!m_pressedTab) {
    return false;
  }
  if (event.type == PointerEvent::Type::Motion) {
    m_dragging |= std::abs(x - m_pressX) > 8 || std::abs(y - m_pressY) > 8;
    if (m_dragging) {
      updateEdgeScroll();
      m_surface.requestLayout();
    }
    return true;
  }
  if (event.type != PointerEvent::Type::Button || event.pressed || event.button != BTN_LEFT) {
    return false;
  }
  const auto* target = dragBar();
  const auto tab = *std::exchange(m_pressedTab, std::nullopt);
  m_edgeScroll.stop();
  if (!std::exchange(m_dragging, false)) {
    m_host.selectTab(m_window, tab);
    return true;
  }
  if (detaches(y)) {
    m_commands.defer(m_window, tab, WorkspaceCommand::Detach);
  } else if (target && m_model.owner(tab) == m_window) {
    m_model.move(tab, m_window, dropIndex(*target, tab, x), target->selected);
  }
  m_surface.requestLayout();
  return true;
}

std::optional<std::pair<luciole::Location, LayoutRect>>
TabStrip::destination(float x, float y, luciole::TabId source) const {
  const auto* bar = barAt(x, y);
  if (!bar) {
    return std::nullopt;
  }
  for (const auto& [tab, button] : bar->buttons) {
    if (tab != m_model.tabFor(source) && button->containsScenePoint(x, y) && m_model.owner(tab) == m_window) {
      if (auto destination = m_host.tabLocation(tab)) {
        float bx = 0, by = 0;
        Node::absolutePosition(button, bx, by);
        return std::pair(*destination, LayoutRect{bx, by, button->width(), button->height()});
      }
    }
  }
  return std::nullopt;
}

const TabStrip::TabBar* TabStrip::barAt(float x, float y) const {
  for (const auto& bar : m_bars) {
    if (bar.scroll && bar.scroll->containsScenePoint(x, y)) {
      return &bar;
    }
  }
  return nullptr;
}

const TabStrip::TabBar* TabStrip::dragBar() const {
  if (const auto* bar = barAt(m_pointerX, m_pointerY)) {
    return bar;
  }
  // Beyond the ends of the bar, keep scrolling and reordering in the source pane.
  for (const auto& bar : m_bars) {
    if (m_pressedTab && bar.closeButtons.contains(*m_pressedTab)) {
      return &bar;
    }
  }
  return nullptr;
}

std::size_t TabStrip::dropIndex(const TabBar& bar, luciole::TabId tab, float x) {
  // The dragged tab leaves its place first, so only the other tabs count.
  std::size_t index = 0;
  for (const auto& [id, button] : bar.buttons) {
    float bx = 0, by = 0;
    Node::absolutePosition(button, bx, by);
    if (id != tab && x > bx + button->width() * 0.5F) {
      ++index;
    }
  }
  return index;
}

bool TabStrip::detaches(float y) const {
  // Single Window has no detach, and detaching a lone tab would only reopen its window.
  const float threshold = m_paneTabs ? m_pressY - m_grabY + kTabStripHeight : kTabDetachY;
  return !m_settings.singleWindow && m_model.windows().at(m_window).tabCount() > 1 && y > threshold;
}

float TabStrip::edgeScrollSpeed() const {
  const auto* bar = dragBar();
  if (!bar
      || !bar->scroll->scrollable()
      || (m_pressedTab && !m_dragging)
      || (m_dragging && (!m_pressedTab || detaches(m_pointerY)))) {
    return 0.0F;
  }
  const auto* scroll = bar->scroll;
  float left = 0.0F;
  float top = 0.0F;
  Node::absolutePosition(scroll, left, top);
  const float right = left + scroll->width();
  const float edgeZone = m_dragging ? kTabEdgeZone : std::min(kTabEdgeZone, scroll->width() * 0.35F);
  if (edgeZone <= 0.0F) {
    return 0.0F;
  }
  const float offset = scroll->scrollOffset();
  // Faster the nearer the pointer is to the end, and at full speed past it. Nothing once the bar is at that end,
  // so the timer stops instead of relaying out the window with nothing to scroll.
  if (m_pointerX < left + edgeZone) {
    return offset <= 0.0F ? 0.0F : -kTabEdgeStep * std::clamp((left + edgeZone - m_pointerX) / edgeZone, 0.0F, 1.0F);
  }
  if (m_pointerX > right - edgeZone) {
    return offset >= scroll->maxScrollOffset()
        ? 0.0F
        : kTabEdgeStep * std::clamp((m_pointerX - right + edgeZone) / edgeZone, 0.0F, 1.0F);
  }
  return 0.0F;
}

void TabStrip::updateEdgeScroll() {
  if (edgeScrollSpeed() == 0.0F) {
    m_edgeScroll.stop();
    return;
  }
  if (m_edgeScroll.active()) {
    return;
  }
  m_edgeScroll.startRepeating(std::chrono::milliseconds(16), [this] {
    const float speed = edgeScrollSpeed();
    if (speed == 0.0F) {
      m_edgeScroll.stop();
      m_hoverDirection = 0;
      return;
    }
    auto* scroll = dragBar()->scroll;
    scroll->requestScrollToOffset(std::clamp(scroll->scrollOffset() + speed, 0.0F, scroll->maxScrollOffset()));
    m_surface.requestLayout();
  });
}

void TabStrip::updateHoverScroll() {
  if (m_dragging) {
    return;
  }
  const float speed = edgeScrollSpeed();
  if (speed == 0.0F) {
    cancelHoverScroll();
    return;
  }
  const int direction = speed < 0.0F ? -1 : 1;
  if (m_edgeScroll.active()) {
    if (m_hoverDirection == direction) {
      return;
    }
    cancelHoverScroll();
  } else if (m_hoverDelay.active()) {
    if (m_hoverDirection == direction) {
      return;
    }
    m_hoverDelay.stop();
  }
  m_hoverDirection = direction;
  m_hoverDelay.start(kTabHoverDwellDelay, [this] {
    if (edgeScrollSpeed() == 0.0F) {
      cancelHoverScroll();
      return;
    }
    updateEdgeScroll();
  });
}

void TabStrip::cancelHoverScroll() {
  m_hoverDelay.stop();
  m_hoverDirection = 0;
  if (!m_dragging) {
    m_edgeScroll.stop();
  }
}

void TabStrip::layoutDrag(Renderer& renderer) const {
  const auto dragged = m_pressedTab && m_dragging ? m_pressedTab : std::nullopt;
  Button* source = nullptr;
  for (const auto& bar : m_bars) {
    for (const auto& [id, button] : bar.buttons) {
      button->setOpacity(id == dragged ? kDraggedTabOpacity : 1.0F);
      if (id == dragged) {
        source = button;
        m_ghostLabel->setText(m_host.tabTitle(id));
      }
    }
  }
  m_ghost->setVisible(source != nullptr);
  m_dropMarker->setVisible(false);
  const auto* target = dragBar();
  if (!source || !target) {
    return;
  }
  const float width = source->width(), height = source->height();
  const auto surfaceWidth = static_cast<float>(m_surface.width());
  const auto surfaceHeight = static_cast<float>(m_surface.height());
  const bool detach = detaches(m_pointerY);
  float sx = 0, sy = 0;
  Node::absolutePosition(source, sx, sy);
  // Within the strip the copy slides along it; pulled out, it follows the pointer freely.
  const float x = std::clamp(m_pointerX - m_grabX, 0.0F, std::max(0.0F, surfaceWidth - width));
  const float y = detach ? std::clamp(m_pointerY - m_grabY, 0.0F, std::max(0.0F, surfaceHeight - height)) : sy;
  m_ghost->arrange(renderer, {x, y, width, height});
  if (detach) {
    return;
  }
  // The marker sits in the gap before the tab the dragged one would land in front of.
  const auto index = dropIndex(*target, *dragged, m_pointerX);
  std::size_t position = 0;
  float markerX = -1;
  for (const auto& [id, button] : target->buttons) {
    if (id == dragged) {
      continue;
    }
    float bx = 0, by = 0;
    Node::absolutePosition(button, bx, by);
    if (position == index) {
      markerX = bx - Style::spaceXs * 0.5F;
      break;
    }
    markerX = bx + button->width() + Style::spaceXs * 0.5F;
    ++position;
  }
  const auto current = static_cast<std::size_t>(
      std::ranges::find(target->buttons, *dragged, &std::pair<luciole::TabId, Button*>::first) - target->buttons.begin()
  );
  // Dropping there would leave the tab where it is.
  if (markerX < 0 || (current < target->buttons.size() && index == current)) {
    return;
  }
  float left = 0, top = 0;
  Node::absolutePosition(target->scroll, left, top);
  markerX = std::clamp(markerX, left, left + target->scroll->width());
  m_dropMarker->setVisible(true);
  m_dropMarker->arrange(renderer, {markerX - 1.5F, top, 3.0F, kTabStripHeight});
}
