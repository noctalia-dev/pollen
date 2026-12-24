#include "shell/control_center/tabs/media_tab.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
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

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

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

MediaTab::~MediaTab() { m_aliveGuard.reset(); }

void MediaTab::openPlayerMenu() {
  if (m_playerMenuPopup == nullptr || m_mpris == nullptr || m_playerMenuButton == nullptr) {
    return;
  }

  const auto pinnedBusName = m_mpris->pinnedPlayerPreference();
  std::vector<ContextMenuControlEntry> entries;
  entries.reserve(m_playerBusNames.size() + 1);
  entries.push_back(
      {.id = 0,
       .label = i18n::tr("control-center.media.active-player"),
       .enabled = true,
       .separator = false,
       .hasSubmenu = false}
  );
  for (std::size_t i = 0; i < m_playerBusNames.size(); ++i) {
    const auto& busName = m_playerBusNames[i];
    const bool selected = pinnedBusName.has_value() && busName == *pinnedBusName;
    std::string identity;
    if (auto it = m_mpris->players().find(busName); it != m_mpris->players().end()) {
      identity = it->second.identity;
    }
    const std::string label = (selected ? "• " : "") + (identity.empty() ? busName : identity);
    entries.push_back(
        {.id = static_cast<std::int32_t>(i + 1),
         .label = label,
         .enabled = true,
         .separator = false,
         .hasSubmenu = false}
    );
  }

  Flex* anchor = m_playerMenuButton->parent() != nullptr ? static_cast<Flex*>(m_playerMenuButton->parent())
                                                         : static_cast<Flex*>(m_rootLayout);
  if (anchor == nullptr) {
    return;
  }

  const auto parentCtx = PanelManager::instance().fallbackPopupParentContext();
  if (!parentCtx.has_value()) {
    return;
  }

  float anchorAbsX = 0.0F;
  float anchorAbsY = 0.0F;
  Node::absolutePosition(anchor, anchorAbsX, anchorAbsY);

  const float scale = contentScale();
  // Floor at the card width so a pre-layout card (width ~0) yields a card-fitting
  // menu instead of an inverted std::clamp range (hi < lo).
  const float minMenuWidth = Style::fontSizeBody * 16 * scale;

  PanelManager::instance().beginAttachedPopup(parentCtx->surface);
  PanelManager::instance().setActivePopup(m_playerMenuPopup.get());

  m_playerMenuPopup->setOnDismissed([parentSurface = parentCtx->surface] {
    PanelManager::instance().clearActivePopup();
    PanelManager::instance().endAttachedPopup(parentSurface);
  });

  m_playerMenuPopup->open(
      ContextMenuPopupRequest{
          .entries = std::move(entries),
          .minMenuWidth = minMenuWidth,
          .maxMenuWidth = Style::menuAutoMaxWidth * scale,
          .maxVisible = 10,
          .anchor =
              PopupAnchorRect{
                  .x = static_cast<std::int32_t>(anchorAbsX),
                  .y = static_cast<std::int32_t>(anchorAbsY),
                  .width = static_cast<std::int32_t>(anchor->width()),
                  .height = static_cast<std::int32_t>(anchor->height()),
              },
          .parent =
              PopupSurfaceParent{
                  .attach = parentCtx->attach,
                  .output = parentCtx->output,
              },
          .pointerParentSurface = parentCtx->surface,
      }
  );
}

std::unique_ptr<Flex> MediaTab::create() {
  if (m_config != nullptr) {
    m_showVisualizer = m_config->config().controlCenter.mediaTab.showVisualizer;
  }
  m_player.setVisualizerEnabled(m_showVisualizer);
  auto tab = m_player.create(contentScale());
  m_rootLayout = tab.get();

  if (m_wayland != nullptr && m_renderContext != nullptr) {
    m_playerMenuPopup = std::make_unique<ContextMenuPopup>(*m_wayland, *m_renderContext);
    m_playerMenuPopup->setOnActivate([this](const ContextMenuControlEntry& entry) {
      const std::weak_ptr<void> aliveGuard = m_aliveGuard;
      DeferredCall::callLater([this, aliveGuard, entry] {
        if (aliveGuard.expired() || m_mpris == nullptr) {
          return;
        }
        if (entry.id == 0) {
          m_mpris->clearPinnedPlayerPreference();
        } else {
          const auto idx = static_cast<std::size_t>(entry.id - 1);
          if (idx < m_playerBusNames.size()) {
            m_mpris->setPinnedPlayerPreference(m_playerBusNames[idx]);
          }
        }
        PanelManager::instance().refresh();
      });
    });
  }

  return tab;
}

std::unique_ptr<Flex> MediaTab::createHeaderActions() {
  const float scale = contentScale();
  if (m_config != nullptr) {
    m_showVisualizer = m_config->config().controlCenter.mediaTab.showVisualizer;
  }
  return ui::row(
      {
          .align = FlexAlign::Center,
          .gap = Style::spaceSm * scale,
      },
      ui::button({
          .out = &m_playerMenuButton,
          .glyph = "headphones",
          .glyphSize = Style::fontSizeBody * scale,
          .enabled = false,
          .variant = ButtonVariant::Ghost,
          .minWidth = Style::controlHeightSm * scale,
          .minHeight = Style::controlHeightSm * scale,
          .padding = Style::spaceXs * scale,
          .onClick =
              [this] {
                if (m_playerBusNames.empty()) {
                  return;
                }
                if (m_playerMenuPopup != nullptr && m_playerMenuPopup->isOpen()) {
                  m_playerMenuPopup->close();
                  PanelManager::instance().clearActivePopup();
                } else {
                  openPlayerMenu();
                }
              },
      }),
      ui::button({
          .out = &m_toggleVisualizerButton,
          .glyph = m_showVisualizer ? "chart-bar" : "chart-bar-off",
          .selected = m_showVisualizer,
          .tooltip = i18n::tr("control-center.media.toggle-visualizer"),
          .onClick = [this] { toggleVisualizer(); },
          .configure = [scale](Button& button) { control_center::configureHeaderButton(button, scale); },
      })
  );
}

void MediaTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (!m_rootLayout) {
    return;
  }
  m_player.layout(renderer, contentWidth, bodyHeight);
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
  syncPlayerMenu();
  m_player.update(renderer);
}

void MediaTab::syncPlayerMenu() {
  if (m_playerMenuButton == nullptr) {
    return;
  }
  m_playerBusNames.clear();
  if (m_mpris != nullptr) {
    for (const auto& player : m_mpris->listPlayers()) {
      m_playerBusNames.push_back(player.busName);
    }
  }
  m_playerMenuButton->setEnabled(!m_playerBusNames.empty());
  m_playerMenuButton->setVisible(!m_playerBusNames.empty());
  if (m_playerBusNames.empty()) {
    dismissTransientUi();
  }
}

void MediaTab::toggleVisualizer() {
  m_showVisualizer = !m_showVisualizer;
  if (m_config != nullptr) {
    m_config->setOverride({"control_center", "media", "show_visualizer"}, m_showVisualizer);
  }
  if (m_toggleVisualizerButton != nullptr) {
    m_toggleVisualizerButton->setGlyph(m_showVisualizer ? "chart-bar" : "chart-bar-off");
    m_toggleVisualizerButton->setSelected(m_showVisualizer);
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
  m_toggleVisualizerButton = nullptr;
  m_playerMenuButton = nullptr;
  if (m_playerMenuPopup != nullptr) {
    PanelManager::instance().clearActivePopup();
    m_playerMenuPopup->close();
  }
  m_playerBusNames.clear();
}

bool MediaTab::dismissTransientUi() {
  if (m_playerMenuPopup == nullptr || !m_playerMenuPopup->isOpen()) {
    return false;
  }
  m_playerMenuPopup->close();
  PanelManager::instance().clearActivePopup();
  return true;
}
