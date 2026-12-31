#include "shell/control_center/tabs/media_tab.h"

#include "config/config_service.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "render/core/render_math.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

  constexpr std::int32_t kFollowPlayer = 0;
  constexpr std::int32_t kToggleVisualizer = -1;

  std::string playerName(const MprisPlayerInfo& player) {
    if (!player.identity.empty()) {
      return player.identity;
    }
    return player.desktopEntry.empty() ? player.busName : player.desktopEntry;
  }

} // namespace

MediaTab::MediaTab(
    MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_mpris(mpris), m_config(config), m_wayland(wayland), m_renderContext(renderContext),
      m_player(
          mpris, httpClient, spectrum,
          {
              .refresh = [] { PanelManager::instance().refresh(); },
              .advance =
                  [] {
                    PanelManager::instance().requestUpdateOnly();
                    PanelManager::instance().requestRedraw();
                  },
              .requestLayout = [] { PanelManager::instance().requestLayout(); },
              .requestFrameTick = [] { PanelManager::instance().requestFrameTick(); },
          }
      ) {}

MediaTab::~MediaTab() = default;

void MediaTab::openPlayerMenu() {
  if (m_playerMenuPopup == nullptr || m_mpris == nullptr || m_playerMenuButton == nullptr) {
    return;
  }
  auto& panels = PanelManager::instance();
  const auto parent = panels.fallbackPopupParentContext();
  if (!parent) {
    return;
  }

  const auto pinned = m_mpris->pinnedPlayerPreference();
  std::vector<ContextMenuControlEntry> entries;
  entries.push_back({
      .id = kFollowPlayer,
      .label = i18n::tr("control-center.media.follow-player"),
      .radio = true,
      .toggleState = pinned ? 0 : 1,
  });
  // Keep the mapping from rows to players stable if another app starts or stops while the menu is open.
  std::vector<std::string> busNames;
  for (const auto& player : m_mpris->listPlayers()) {
    busNames.push_back(player.busName);
    entries.push_back({
        .id = static_cast<std::int32_t>(busNames.size()),
        .label = playerName(player),
        .radio = true,
        .toggleState = pinned == player.busName ? 1 : 0,
    });
  }
  entries.push_back({.separator = true});
  entries.push_back({
      .id = kToggleVisualizer,
      .label = i18n::tr("control-center.media.show-visualizer"),
      .checkmark = true,
      .toggleState = m_showVisualizer ? 1 : 0,
  });

  m_playerMenuPopup->setOnActivate([this, busNames = std::move(busNames)](const ContextMenuControlEntry& entry) {
    if (entry.id == kToggleVisualizer) {
      toggleVisualizer();
    } else if (entry.id == kFollowPlayer) {
      m_mpris->clearPinnedPlayerPreference();
    } else if (entry.id > 0 && static_cast<std::size_t>(entry.id) <= busNames.size()) {
      m_mpris->setPinnedPlayerPreference(busNames[static_cast<std::size_t>(entry.id - 1)]);
    }
    PanelManager::instance().refresh();
  });
  m_playerMenuPopup->setOnDismissed([surface = parent->surface] {
    if (auto* manager = PanelManager::current()) {
      manager->clearActivePopup();
      manager->endAttachedPopup(surface);
    }
  });

  float x = 0.0F;
  float y = 0.0F;
  Node::absolutePosition(m_playerMenuButton, x, y);
  const float scale = contentScale();
  m_playerMenuPopup->open({
      .entries = std::move(entries),
      .minMenuWidth = Style::fontSizeBody * 16 * scale,
      .maxMenuWidth = Style::menuAutoMaxWidth * scale,
      .contentScale = scale,
      .maxVisible = 10,
      .anchor =
          {.x = static_cast<std::int32_t>(x),
           .y = static_cast<std::int32_t>(y),
           .width = static_cast<std::int32_t>(m_playerMenuButton->width()),
           .height = static_cast<std::int32_t>(m_playerMenuButton->height())},
      .parent = {.attach = parent->attach, .output = parent->output},
      .pointerParentSurface = parent->surface,
      .placement = ContextMenuPopupPlacement{
          .anchor = Style::rtl() ? XDG_POSITIONER_ANCHOR_BOTTOM_LEFT : XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT,
          .gravity = Style::rtl() ? XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT : XDG_POSITIONER_GRAVITY_BOTTOM_LEFT,
          .offsetY = static_cast<std::int32_t>(scaled(Style::spaceXs)),
      },
  });
  if (m_playerMenuPopup->isOpen()) {
    panels.beginAttachedPopup(parent->surface);
    panels.setActivePopup(m_playerMenuPopup.get());
  }
}

std::unique_ptr<Flex> MediaTab::create() {
  if (m_config != nullptr) {
    m_showVisualizer = m_config->config().controlCenter.mediaTab.showVisualizer;
  }
  m_player.setVisualizerEnabled(m_showVisualizer);
  auto tab = m_player.create(contentScale(), MediaPlayer::Presentation::Panel);
  m_rootLayout = tab.get();
  if (m_wayland != nullptr && m_renderContext != nullptr) {
    m_playerMenuPopup = std::make_unique<ContextMenuPopup>(*m_wayland, *m_renderContext);
  }
  return tab;
}

std::unique_ptr<Flex> MediaTab::createHeaderActions() {
  const float scale = contentScale();
  const auto player = m_mpris != nullptr ? m_mpris->activePlayer() : std::nullopt;
  auto button = ui::button({
      .out = &m_playerMenuButton,
      .text = player ? playerName(*player) : i18n::tr("control-center.media.player"),
      .font = TextFont{.size = Style::fontSizeBody * scale},
      .variant = ButtonVariant::Ghost,
      .maxWidth = Style::fontSizeBody * 16 * scale,
      .padding = Style::spaceSm * scale,
      .gap = Style::spaceSm * scale,
      .onClick = [this] {
        if (!dismissTransientUi()) {
          openPlayerMenu();
        }
      },
  });
  button->addChild(
      ui::glyph({
          .glyph = "chevron-down",
          .glyphSize = Style::baseGlyphSize * scale,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
      })
  );
  return ui::row({.align = FlexAlign::Center}, std::move(button));
}

void MediaTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (!m_rootLayout) {
    return;
  }
  m_player.layout(renderer, contentWidth, std::max(1.0F, bodyHeight - waveInset()));
  float outline = 0.0F;
  if (m_config != nullptr) {
    const auto& shell = m_config->config().shell;
    if (shell.panel.controlCenterPlacement == PanelPlacement::Attached) {
      outline = shell.material.outlineWidth;
    } else if (shell.panel.borders) {
      outline = shell.panel.borderWidth;
    }
  }
  // Reach through the panel padding to the inside of the card's outline, but start past its rounded corners.
  const float bleed = scaled(control_center::kViewInset + Style::panelPadding)
      - std::max(outline, Style::scaledRadiusXl(contentScale()));
  // Round at the resting position. Node::absolutePosition() would include the opening animation's scale.
  float originY = 0.0F;
  for (const Node* node = m_rootLayout; node != nullptr; node = node->parent()) {
    originY += node->y();
  }
  const float cardBottom = originY + bodyHeight + scaled(Style::borderWidth + Style::panelPadding);
  // The outline can start inside a buffer pixel at fractional scales. Fill that pixel only when the outline covers
  // less than 40% of it, so the wave meets the outline without a visible gap or bleed.
  const float bufferScale = renderer.bufferScale().y;
  const float waveBottom = ceilToBufferPixel(cardBottom - outline - 0.6F / bufferScale, bufferScale);
  m_player.placeVisualizer(-bleed, waveBottom - originY, contentWidth + 2 * bleed);
}

void MediaTab::doUpdate(Renderer& renderer) {
  if (!m_active) {
    return;
  }
  m_player.update(renderer);
  if (m_playerMenuButton != nullptr) {
    const auto& player = m_player.displayedPlayer();
    const auto name = player ? playerName(*player) : i18n::tr("control-center.media.player");
    if (m_playerMenuButton->label()->text() != name) {
      m_playerMenuButton->setText(name);
      PanelManager::instance().requestLayout();
    }
  }
}

void MediaTab::toggleVisualizer() {
  m_showVisualizer = !m_showVisualizer;
  if (m_config != nullptr) {
    m_config->setOverride({"control_center", "media", "show_visualizer"}, m_showVisualizer);
  }
  m_player.setVisualizerEnabled(m_showVisualizer);
}

void MediaTab::onFrameTick(float deltaMs, Renderer& /*renderer*/) { m_player.onFrameTick(deltaMs); }

void MediaTab::setActive(bool active) {
  m_active = active;
  m_player.setActive(active);
}

void MediaTab::onClose() {
  m_player.reset();
  m_active = false;
  m_rootLayout = nullptr;
  m_playerMenuButton = nullptr;
  (void)dismissTransientUi();
}

bool MediaTab::dismissTransientUi() {
  if (m_playerMenuPopup == nullptr || !m_playerMenuPopup->isOpen()) {
    return false;
  }
  m_playerMenuPopup->close();
  return true;
}
