#include "shell/session/session_panel.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "render/scene/input_dispatcher.h"
#include "shell/panel/panel_manager.h"
#include "shell/session/countdown_ring.h"
#include "shell/session/session_action_meta.h"
#include "shell/session/session_action_runner.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/flex.h"
#include "ui/controls/grid_view.h"
#include "ui/controls/label.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/scroll_into_view.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

  constexpr Logger kLog("session");
  constexpr std::size_t kMaxColumns = 5;
  constexpr std::size_t kMaxRows = 4;
  constexpr float kTileWidth = Style::fontSizeBody * 11.0F;
  constexpr float kTileHeight = Style::controlHeightLg * 2.0F + Style::spaceMd * 2.0F;
  constexpr float kGlyphSize = Style::baseGlyphSize * 2.0F;
  constexpr float kTileGap = Style::spaceSm;

  Button::ButtonPalette actionPalette(SessionActionButtonVariant variant) {
    switch (variant) {
    case SessionActionButtonVariant::Default:
      return Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainer));
    case SessionActionButtonVariant::Primary:
      return Button::defaultPalette(ButtonVariant::Primary);
    case SessionActionButtonVariant::Secondary:
      return Button::defaultPalette(ButtonVariant::Secondary);
    case SessionActionButtonVariant::Destructive:
      return Button::surfacePalette(colorSpecFromRole(ColorRole::ErrorContainer), ColorRole::OnErrorContainer);
    case SessionActionButtonVariant::Outline:
      return Button::defaultPalette(ButtonVariant::Outline);
    case SessionActionButtonVariant::Ghost:
      return Button::defaultPalette(ButtonVariant::Ghost);
    }
    return Button::defaultPalette(ButtonVariant::Default);
  }

} // namespace

std::vector<SessionPanelActionConfig> SessionPanel::effectiveActions() const {
  std::vector<SessionPanelActionConfig> src =
      m_config != nullptr ? m_config->config().shell.session.actions : defaultSessionPanelActions();

  std::vector<SessionPanelActionConfig> out;
  out.reserve(src.size());
  for (const auto& row : src) {
    if (!row.enabled) {
      continue;
    }
    if (!session_action::isKnown(row.action)) {
      kLog.warn("session panel: skipping unknown action \"{}\"", row.action);
      continue;
    }
    if (row.action == "command" && (!row.command.has_value() || StringUtils::trim(*row.command).empty())) {
      kLog.warn("session panel: skipping \"command\" entry with no command");
      continue;
    }
    if ((row.action == "lock" || row.action == "lock_and_suspend")
        && m_config != nullptr
        && !m_config->isLockScreenEnabled()) {
      continue;
    }
    out.push_back(row);
  }
  return out;
}

PanelPlacement SessionPanel::panelPlacement() const noexcept {
  return m_config != nullptr ? m_config->config().shell.panel.sessionPlacement : PanelPlacement::Attached;
}

std::size_t SessionPanel::columnCount(std::size_t count) const {
  if (m_config && m_config->config().shell.session.grid) {
    const auto columns = static_cast<std::size_t>(std::max(1, m_config->config().shell.session.gridColumns));
    return std::min(count, columns);
  }
  return count <= kMaxColumns ? count : std::min(kMaxColumns, (count + 1) / 2);
}

float SessionPanel::preferredWidth() const {
  const auto count = effectiveActions().size();
  const auto columns = static_cast<float>(count == 0 ? 2 : columnCount(count));
  return scaled(2.0F * Style::panelPadding + columns * kTileWidth + (columns - 1.0F) * kTileGap);
}

float SessionPanel::preferredHeight() const {
  const std::size_t count = std::max<std::size_t>(1, effectiveActions().size());
  const std::size_t columns = columnCount(count);
  const auto rows = static_cast<float>(std::min((count + columns - 1) / columns, kMaxRows));
  return scaled(2.0F * Style::panelPadding + rows * kTileHeight + (rows - 1.0F) * kTileGap);
}

void SessionPanel::create() {
  const float scale = contentScale();
  m_visibleEntries = effectiveActions();
  m_actions.assign(m_visibleEntries.size(), {});
  auto scroll = ui::scrollView(
      {.out = &m_scroll,
       .contentScale = scale,
       .scrollbarVisible = true,
       .viewportPaddingH = 0.0F,
       .viewportPaddingV = 0.0F,
       .flexGrow = 1.0F,
       .configure = [](ScrollView& view) {
         view.clearFill();
         view.clearBorder();
         view.content()->setAlign(FlexAlign::Stretch);
       }}
  );

  if (m_visibleEntries.empty()) {
    scroll->content()->addChild(
        ui::row(
            {.align = FlexAlign::Center, .justify = FlexJustify::Center, .height = scaled(kTileHeight)},
            ui::label(
                {.text = i18n::tr("session.empty"),
                 .fontSize = scaled(Style::fontSizeBody),
                 .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
            )
        )
    );
  } else {
    auto grid = std::make_unique<GridView>();
    grid->setColumns(columnCount(m_visibleEntries.size()));
    grid->setColumnGap(scaled(kTileGap));
    grid->setStretchItems(true);
    grid->setUniformCellSize(true);
    grid->setMinCellHeight(scaled(kTileHeight));
    for (std::size_t i = 0; i < m_visibleEntries.size(); ++i) {
      grid->addChild(createActionButton(i));
    }
    scroll->content()->addChild(std::move(grid));
  }

  setRoot(std::move(scroll));
  if (m_animations != nullptr) {
    root()->setAnimationManager(m_animations);
  }
}

std::unique_ptr<Button> SessionPanel::createActionButton(std::size_t index) {
  const auto& cfg = m_visibleEntries[index];
  auto& view = m_actions[index];
  const auto colors = actionPalette(cfg.variant);
  auto button = ui::button(
      {.out = &view.button,
       .text = cfg.label && !cfg.label->empty() ? *cfg.label : i18n::tr(session_action::labelKey(cfg.action)),
       .fontSize = scaled(Style::fontSizeBody),
       .controlHeight = scaled(kTileHeight),
       .customPalette = colors,
       .surfaceOpacity = panelCardOpacity(),
       .paddingV = 0.0F,
       .paddingH = scaled(Style::spaceSm),
       .gap = scaled(Style::spaceSm),
       .styleRadius = Style::radiusLg,
       .styleRadiusScale = contentScale(),
       .onClick = [this, index] { armEntry(index); }}
  );
  button->setTabStop(false);
  button->setDirection(FlexDirection::Vertical);
  button->setAlign(FlexAlign::Center);
  button->setJustify(FlexJustify::Center);
  button->label()->setFontWeight(FontWeight::SemiBold);

  // The timer replaces only the icon so the action and shortcut stay visible.
  auto icon = ui::row(
      {.align = FlexAlign::Center, .justify = FlexJustify::Center, .height = scaled(kGlyphSize)},
      ui::glyph(
          {.out = &view.glyph,
           .glyph = cfg.glyph && !cfg.glyph->empty() ? *cfg.glyph : session_action::defaultGlyph(cfg.action),
           .glyphSize = scaled(kGlyphSize),
           .color = cfg.variant == SessionActionButtonVariant::Default ? colorSpecFromRole(ColorRole::Primary)
                                                                       : colors.normal.label}
      )
  );
  if (cfg.countdownSeconds > 0.0) {
    auto ring = std::make_unique<CountdownRing>();
    ring->setRingSize(scaled(kGlyphSize));
    ring->setThickness(scaled(Style::emphasizedBorderWidth));
    ring->setFontSize(scaled(Style::fontSizeBody));
    ring->setVisible(false);
    view.ring = ring.get();
    icon->addChild(std::move(ring));
  }
  button->insertChildAt(0, std::move(icon));

  if (cfg.shortcut && cfg.shortcut->sym != 0 && (!m_config || m_config->config().shell.session.showShortcuts)) {
    button->addChild(
        ui::row(
            {.out = &view.shortcut,
             .align = FlexAlign::Center,
             .justify = FlexJustify::Center,
             .paddingH = scaled(Style::spaceXs),
             .fill = colorSpecFromRole(ColorRole::Surface),
             .styleRadius = Style::radiusSm,
             .styleRadiusScale = contentScale(),
             .minWidth = scaled(Style::fontSizeHeader),
             .height = scaled(Style::fontSizeTitle),
             .participatesInLayout = false},
            ui::label(
                {.out = &view.shortcutText,
                 .text = keyChordDisplayLabel(*cfg.shortcut),
                 .fontSize = scaled(Style::fontSizeMini),
                 .fontWeight = FontWeight::SemiBold,
                 .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                 .maxLines = 1,
                 .ellipsize = TextEllipsize::Middle}
            )
        )
    );
  }
  return button;
}

void SessionPanel::onPanelCardOpacityChanged(float opacity) {
  for (const auto& view : m_actions) {
    view.button->setSurfaceOpacity(opacity);
  }
}

void SessionPanel::onOpen(std::string_view /*context*/) {
  m_selectedIndex.reset();
  m_pendingCountdown.reset();
  m_actionQueued = false;
  updateSelectionVisuals();
}

void SessionPanel::armEntry(std::size_t index) {
  if (index >= m_visibleEntries.size() || m_actionQueued) {
    return;
  }
  const double duration = m_visibleEntries[index].countdownSeconds * 1000.0;
  auto* ring = m_actions[index].ring;
  if (!ring || (m_pendingCountdown && m_pendingCountdown->index == index)) {
    executeEntry(index);
    return;
  }

  m_pendingCountdown = PendingCountdown{.index = index, .remainingMs = duration, .totalMs = duration};
  m_selectedIndex = index;
  ring->setSeconds(static_cast<int>(std::ceil(duration / 1000.0)));
  ring->setProgress(1.0F);
  updateSelectionVisuals();
  PanelManager::instance().requestFrameTick();
}

void SessionPanel::executeEntry(std::size_t index) {
  if (index >= m_visibleEntries.size() || m_actionQueued) {
    return;
  }
  SessionActionRunner* const actionRunner = m_actionRunner;
  if (actionRunner == nullptr) {
    kLog.warn("session panel: action runner unavailable");
    return;
  }

  const SessionPanelActionConfig cfg = m_visibleEntries[index];
  m_actionQueued = true;
  m_pendingCountdown.reset();
  DeferredCall::callLater([actionRunner, cfg] {
    auto& manager = PanelManager::instance();
    if (cfg.action == "lock" || cfg.action == "lock_and_suspend") {
      manager.closePanelForCapture([actionRunner, cfg] { actionRunner->invoke(cfg); });
      return;
    }
    manager.closePanel(/*animateClose=*/false);
    actionRunner->invoke(cfg);
  });
}

void SessionPanel::cancelCountdown() {
  m_pendingCountdown.reset();
  updateSelectionVisuals();
}

void SessionPanel::onFrameTick(float deltaMs, Renderer& /*renderer*/) {
  if (!m_pendingCountdown) {
    return;
  }
  auto& countdown = *m_pendingCountdown;
  const auto seconds = std::ceil(countdown.remainingMs / 1000.0);
  countdown.remainingMs -= deltaMs;
  if (countdown.remainingMs <= 0.0) {
    executeEntry(countdown.index);
    return;
  }
  auto* ring = m_actions[countdown.index].ring;
  const auto remaining = std::ceil(countdown.remainingMs / 1000.0);
  if (remaining != seconds) {
    ring->setSeconds(static_cast<int>(remaining));
    PanelManager::instance().requestLayout();
  }
  ring->setProgress(static_cast<float>(countdown.remainingMs / countdown.totalMs));
  PanelManager::instance().requestFrameTick();
  PanelManager::instance().refresh();
}

bool SessionPanel::handleGlobalKey(
    std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool repeat
) {
  if (!pressed || preedit || m_actions.empty()) {
    return false;
  }
  const auto matches = [=](KeybindAction action) { return KeybindMatcher::matches(action, sym, modifiers); };
  if (matches(KeybindAction::Cancel)) {
    if (!m_pendingCountdown) {
      return false;
    }
    cancelCountdown();
    return true;
  }

  for (std::size_t i = 0; i < m_visibleEntries.size(); ++i) {
    const auto& shortcut = m_visibleEntries[i].shortcut;
    if (shortcut && keyChordMatches(*shortcut, sym, modifiers)) {
      if (!repeat) {
        armEntry(i);
      }
      return true;
    }
  }

  if (m_selectedIndex && matches(KeybindAction::Validate)) {
    if (!repeat) {
      armEntry(*m_selectedIndex);
    }
    return true;
  }

  const bool backward =
      matches(KeybindAction::Left) || matches(KeybindAction::Up) || matches(KeybindAction::TabPrevious);
  if (!backward
      && !matches(KeybindAction::Right)
      && !matches(KeybindAction::Down)
      && !matches(KeybindAction::TabNext)) {
    return false;
  }
  const std::size_t count = m_actions.size();
  const auto step = matches(KeybindAction::Up) || matches(KeybindAction::Down) ? columnCount(count) : 1;
  std::size_t next = backward ? count - 1 : 0;
  if (m_selectedIndex) {
    if (backward ? *m_selectedIndex < step : *m_selectedIndex + step >= count) {
      return true;
    }
    next = backward ? *m_selectedIndex - step : *m_selectedIndex + step;
  }
  m_selectedIndex = next;
  if (m_pendingCountdown) {
    cancelCountdown();
  } else {
    updateSelectionVisuals();
  }
  return true;
}

void SessionPanel::updateSelectionVisuals() {
  for (std::size_t i = 0; i < m_actions.size(); ++i) {
    const auto& view = m_actions[i];
    const bool pending = m_pendingCountdown && m_pendingCountdown->index == i;
    if (view.ring && view.ring->visible() != pending) {
      view.glyph->setVisible(!pending);
      view.ring->setVisible(pending);
      PanelManager::instance().requestLayout();
    }
    view.button->setSelected(pending);
    view.button->setKeyboardFocusHint(!pending && m_selectedIndex == i && InputDispatcher::keyboardModality());
  }
  if (m_selectedIndex) {
    scrollNodeIntoScrollView(*m_scroll, nullptr, *m_actions[*m_selectedIndex].button, 0.0F);
  }
  PanelManager::instance().refresh();
}

void SessionPanel::doLayout(Renderer& renderer, float width, float height) {
  m_scroll->setSize(width, height);
  m_scroll->layout(renderer);
  const float inset = scaled(Style::spaceSm);
  const auto truncated = [&renderer](const Label& label) {
    return label.maxWidth() > 0.0F
        && renderer.measureText(label.text(), label.fontSize(), label.font()).width > label.maxWidth();
  };
  for (const auto& view : m_actions) {
    const auto& label = *view.button->label();
    std::string tooltip = truncated(label) ? label.text() : "";
    if (view.shortcut) {
      view.shortcutText->setMaxWidth(std::max(1.0F, view.button->width() - 2.0F * (inset + scaled(Style::spaceXs))));
      view.shortcut->layout(renderer);
      const float x = Style::rtl() ? inset : view.button->width() - inset - view.shortcut->width();
      view.shortcut->setPosition(x, inset);
      if (truncated(*view.shortcutText)) {
        tooltip = label.text() + " (" + view.shortcutText->text() + ")";
      }
    }
    view.button->setTooltip(tooltip);
  }
}

void SessionPanel::onClose() {
  m_pendingCountdown.reset();
  m_selectedIndex.reset();
  m_scroll = nullptr;
  m_visibleEntries.clear();
  m_actions.clear();
  clearReleasedRoot();
}
