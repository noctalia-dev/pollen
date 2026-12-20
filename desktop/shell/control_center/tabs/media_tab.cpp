#include "shell/control_center/tabs/media_tab.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/mpris/mpris_art.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "net/http_client.h"
#include "pipewire/pipewire_spectrum.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "shell/visuals/audio_visualizer.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace control_center;
using namespace mpris;

namespace {

  const Logger kLog{"media_tab"};

  constexpr float kArtworkSize = Style::controlHeightLg * 4 + Style::spaceMd;
  constexpr float kMediaControlsHeight = Style::controlHeightLg;
  constexpr float kMediaPlayPauseHeight = kMediaControlsHeight + Style::spaceMd;
  constexpr float kSeekBarHeight = kSliderThumbSize + 2 * Style::spaceXs;
  constexpr auto kNoActivePlayerGrace = std::chrono::milliseconds(2000);
  constexpr auto kTransientPositionRegressionWindow = std::chrono::milliseconds(1500);
  constexpr std::int64_t kTransientPositionRegressionFloorUs = 5'000'000;
  constexpr std::int64_t kTransientPositionRegressionCeilingUs = 1'500'000;
  constexpr std::int64_t kTransientPositionRegressionDeltaUs = 5'000'000;
  constexpr std::int64_t kSeekArrivedToleranceUs = 1'500'000;
  constexpr std::int64_t kSeekNearZeroUs = 2'000'000;
  constexpr auto kProgressSettleHold = std::chrono::milliseconds(2500);
  constexpr auto kPendingSeekTimeout = std::chrono::milliseconds(5000);

  std::string_view playPauseGlyph(const std::string& playbackStatus) {
    return playbackStatus == "Playing" ? "media-pause" : "media-play";
  }

  int mediaTabArtDecodeSize(float scale) { return static_cast<int>(std::round(kArtworkSize * scale)); }

  std::string_view repeatGlyph(const std::string& loopStatus) {
    return loopStatus == "Track" ? "repeat-once" : "repeat";
  }

  ButtonVariant toggleVariant(bool active) { return active ? ButtonVariant::Primary : ButtonVariant::Ghost; }
  constexpr int kVisualizerBandCount = 32;

} // namespace

MediaTab::MediaTab(
    MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_mpris(mpris), m_httpClient(httpClient), m_spectrum(spectrum), m_config(config), m_wayland(wayland),
      m_renderContext(renderContext) {}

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

  if (m_config != nullptr) {
    m_playerMenuPopup->setShadowConfig(m_config->config().shell.shadow);
  }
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

  m_playerMenuOpen = true;
}

std::unique_ptr<Flex> MediaTab::create() {
  const float scale = contentScale();

  if (m_config != nullptr) {
    m_showVisualizer = m_config->config().controlCenter.mediaTab.showVisualizer;
  }

  auto tab = ui::column(
      {.out = &m_rootLayout,
       .align = FlexAlign::Stretch,
       .gap = Style::spaceSm * scale,
       .paddingH = Style::spaceSm * scale}
  );
  auto top = ui::row({.align = FlexAlign::Center, .gap = Style::spaceLg * scale, .flexGrow = 1.0F});
  auto artworkRow = ui::row(
      {.out = &m_artworkRow,
       .align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
       .styleRadius = Style::radiusXl,
       .styleRadiusScale = scale},
      ui::glyph(
          {.glyph = "music",
           .glyphSize = Style::baseGlyphSize * 3 * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      ),
      ui::image({
          .out = &m_artwork,
          .fit = ImageFit::Cover,
          .styleRadius = Style::radiusXl,
          .styleRadiusScale = scale,
          .width = kArtworkSize * scale,
          .height = kArtworkSize * scale,
          .configure = [](Image& image) {
            image.setParticipatesInLayout(false);
            image.setAsyncReadyCallback([&image] {
              if (image.loadState() == ImageLoadState::Failed) {
                kLog.warn(R"(artwork load failed path="{}")", image.sourcePath());
              }
              PanelManager::instance().requestLayout();
            });
          },
      })
  );
  top->addChild(std::move(artworkRow));
  auto info = ui::column(
      {.align = FlexAlign::Stretch, .justify = FlexJustify::Center, .gap = Style::spaceSm * scale, .flexGrow = 1.0F}
  );
  info->addChild(
      ui::label(
          {.out = &m_trackTitle,
           .text = i18n::tr("control-center.media.nothing-playing"),
           .fontSize = Style::fontSizeHeader * 1.35F * scale,
           .fontWeight = FontWeight::Bold,
           .maxLines = 1}
      )
  );
  info->addChild(
      ui::label(
          {.out = &m_trackArtist,
           .text = i18n::tr("control-center.media.start-playback"),
           .fontSize = Style::fontSizeHeader * scale,
           .maxLines = 1}
      )
  );
  info->addChild(
      ui::label(
          {.out = &m_trackAlbum,
           .fontSize = Style::fontSizeTitle * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 1,
           .visible = false}
      )
  );
  auto visualizerColumn = ui::column(
      {.out = &m_visualizerColumn, .align = FlexAlign::Stretch, .height = Style::controlHeight * 1.5F * scale}
  );
  auto visualizerBody = ui::row({
      .out = &m_visualizerBody,
      .align = FlexAlign::Stretch,
      .justify = FlexJustify::Start,
      .fillWidth = true,
      .flexGrow = 1.0F,
  });

  auto visualizerSpectrum = std::make_unique<AudioVisualizer>();
  visualizerSpectrum->setGradient(colorSpecFromRole(ColorRole::Primary), colorSpecFromRole(ColorRole::Primary));
  visualizerSpectrum->setOrientation(AudioSpectrumOrientation::Horizontal);
  visualizerSpectrum->setMirrored(false);
  visualizerSpectrum->setCentered(false);
  visualizerSpectrum->setValues(std::vector<float>(kVisualizerBandCount, 0.0F));
  visualizerSpectrum->tick(0.0F);
  visualizerSpectrum->setFlexGrow(1.0F);
  m_visualizerSpectrum = visualizerSpectrum.get();
  visualizerBody->addChild(std::move(visualizerSpectrum));
  visualizerColumn->addChild(std::move(visualizerBody));
  visualizerColumn->setVisible(m_showVisualizer);
  info->addChild(std::move(visualizerColumn));
  top->addChild(std::move(info));
  tab->addChild(std::move(top));
  tab->addChild(
      ui::slider({
          .out = &m_progressSlider,
          .minValue = 0.0F,
          .maxValue = 100.0F,
          .step = 1.0F,
          .trackHeight = kSliderTrackHeight * scale,
          .thumbSize = kSliderThumbSize * scale,
          .controlHeight = kSeekBarHeight * scale,
          .wheelAdjustEnabled = false,
          .onValueChanged =
              [this](double value) {
                if (m_syncingProgress || m_mpris == nullptr) {
                  return;
                }
                const auto active = m_mpris->activePlayer();
                const auto targetUs = static_cast<std::int64_t>(std::llround(value * 1000000.0));
                const auto now = std::chrono::steady_clock::now();
                m_positionUs = targetUs;
                m_positionSampleAt = now;
                m_pendingSeekBusName = active.has_value()
                    ? active->busName
                    : (!m_positionBusName.empty() ? m_positionBusName : std::string{});
                m_pendingSeekUs = targetUs;
                m_pendingSeekUntil = now + kPendingSeekTimeout;
                m_progressSettleUntil = now + kProgressSettleHold;
              },
          .onDragEnd =
              [this] {
                if (m_syncingProgress || m_mpris == nullptr || m_progressSlider == nullptr) {
                  return;
                }
                commitPendingSeek(m_progressSlider->value());
              },
      })
  );

  tab->addChild(
      ui::row(
          {.justify = FlexJustify::SpaceBetween},
          ui::label({.out = &m_elapsed, .fontSize = Style::fontSizeCaption * scale}),
          ui::label({.out = &m_duration, .fontSize = Style::fontSizeCaption * scale})
      )
  );
  auto controls = ui::row({
      .align = FlexAlign::Center,
      .gap = Style::spaceMd * scale,
  });

  controls->addChild(
      ui::button({
          .out = &m_shuffleButton,
          .glyph = "shuffle",
          .glyphSize = kActionGlyphSize * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = kMediaControlsHeight * scale,
          .minHeight = kMediaControlsHeight * scale,
          .padding = Style::spaceSm * scale,
          .radius = kMediaPlayPauseHeight * scale / 2,
          .onClick = [this] {
            const std::weak_ptr<void> aliveGuard = m_aliveGuard;
            DeferredCall::callLater([this, aliveGuard] {
              if (aliveGuard.expired() || m_mpris == nullptr) {
                return;
              }
              const bool enabled = m_mpris->shuffleActive().value_or(false);
              m_mpris->setShuffleActive(!enabled);
              PanelManager::instance().refresh();
            });
          },
      })
  );
  controls->addChild(
      ui::button({
          .out = &m_prevButton,
          .glyph = "media-prev",
          .glyphSize = kActionGlyphSize * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = kMediaControlsHeight * scale,
          .minHeight = kMediaControlsHeight * scale,
          .padding = Style::spaceSm * scale,
          .radius = kMediaPlayPauseHeight * scale / 2,
          .onClick = [this] {
            const std::weak_ptr<void> aliveGuard = m_aliveGuard;
            DeferredCall::callLater([this, aliveGuard] {
              if (aliveGuard.expired() || m_mpris == nullptr) {
                return;
              }
              m_mpris->previousActive();
              PanelManager::instance().refresh();
            });
          },
      })
  );

  controls->addChild(
      ui::button({
          .out = &m_playPauseButton,
          .glyph = "media-play",
          .glyphSize = Style::baseGlyphSize * 1.5F * scale,
          .variant = ButtonVariant::Primary,
          .minWidth = kMediaPlayPauseHeight * scale,
          .minHeight = kMediaPlayPauseHeight * scale,
          .padding = Style::spaceSm * scale,
          .radius = kMediaPlayPauseHeight * scale / 2,
          .onClick = [this] {
            const std::weak_ptr<void> aliveGuard = m_aliveGuard;
            DeferredCall::callLater([this, aliveGuard] {
              if (aliveGuard.expired() || m_mpris == nullptr) {
                return;
              }
              m_mpris->playPauseActive();
              PanelManager::instance().refresh();
            });
          },
      })
  );

  controls->addChild(
      ui::button({
          .out = &m_nextButton,
          .glyph = "media-next",
          .glyphSize = kActionGlyphSize * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = kMediaControlsHeight * scale,
          .minHeight = kMediaControlsHeight * scale,
          .padding = Style::spaceSm * scale,
          .radius = kMediaPlayPauseHeight * scale / 2,
          .onClick = [this] {
            const std::weak_ptr<void> aliveGuard = m_aliveGuard;
            DeferredCall::callLater([this, aliveGuard] {
              if (aliveGuard.expired() || m_mpris == nullptr) {
                return;
              }
              m_mpris->nextActive();
              PanelManager::instance().refresh();
            });
          },
      })
  );

  controls->addChild(
      ui::button({
          .out = &m_repeatButton,
          .glyph = "repeat",
          .glyphSize = kActionGlyphSize * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = kMediaControlsHeight * scale,
          .minHeight = kMediaControlsHeight * scale,
          .padding = Style::spaceSm * scale,
          .radius = kMediaPlayPauseHeight * scale / 2,
          .onClick = [this] {
            const std::weak_ptr<void> aliveGuard = m_aliveGuard;
            DeferredCall::callLater([this, aliveGuard] {
              if (aliveGuard.expired() || m_mpris == nullptr) {
                return;
              }
              const auto current = m_mpris->loopStatusActive().value_or("None");
              const std::string next = current == "None" ? "Playlist" : (current == "Playlist" ? "Track" : "None");
              m_mpris->setLoopStatusActive(next);
              PanelManager::instance().refresh();
            });
          },
      })
  );

  auto controlsRow = ui::row({
      .align = FlexAlign::Center,
      .justify = FlexJustify::Center,
      .gap = 0.0F,
      .fillWidth = true,
  });
  controlsRow->addChild(std::move(controls));
  tab->addChild(std::move(controlsRow));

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
  const auto controlsHeight =
      scaled(kMediaPlayPauseHeight + kSeekBarHeight + Style::fontSizeCaption + 3 * Style::spaceSm);
  const auto side = std::clamp(bodyHeight - controlsHeight, scaled(2 * Style::controlHeight), scaled(kArtworkSize));
  m_artworkRow->setSize(side, side);
  m_artwork->setSize(side, side);
  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
  m_artwork->layout(renderer);
  if (m_showVisualizer && m_visualizerBody != nullptr && m_visualizerSpectrum != nullptr) {
    const float bodyWidth = std::max(
        0.0F, m_visualizerBody->width() - (m_visualizerBody->paddingLeft() + m_visualizerBody->paddingRight())
    );
    const float bodyHeightAvail = std::max(
        0.0F, m_visualizerBody->height() - (m_visualizerBody->paddingTop() + m_visualizerBody->paddingBottom())
    );
    const float spectrumWidth = std::max(1.0F, bodyWidth);
    const float spectrumHeight = std::max(1.0F, bodyHeightAvail);
    m_visualizerSpectrum->setSize(spectrumWidth, spectrumHeight);
    m_visualizerBody->layout(renderer);
  }
}

void MediaTab::doUpdate(Renderer& renderer) {
  if (!m_active) {
    m_progressTimer.stop();
    return;
  }
  if (m_visualizerSpectrum) {
    m_visualizerSpectrum->setVisible(m_spectrum && !m_spectrum->idle());
  }
  if (m_showVisualizer
      && m_visualizerSpectrum != nullptr
      && m_spectrum != nullptr
      && m_spectrumListenerId != 0
      && (!m_spectrum->idle() || !m_visualizerSpectrum->converged())) {
    m_visualizerSpectrum->setValues(m_spectrum->values(m_spectrumListenerId));
  }

  const auto active = m_mpris != nullptr ? m_mpris->activePlayer() : std::nullopt;
  const auto now = std::chrono::steady_clock::now();
  const bool hasPendingSeek = m_pendingSeekUs >= 0 && now < m_pendingSeekUntil;
  const bool withinProgressSettle =
      m_progressSettleUntil != std::chrono::steady_clock::time_point{} && now < m_progressSettleUntil;
  const bool playing = active.has_value() && active->playbackStatus == "Playing";
  if (playing || hasPendingSeek || withinProgressSettle) {
    if (!m_progressTimer.active()) {
      m_progressTimer.startRepeating(std::chrono::milliseconds(1000), [this] {
        if (!m_active) {
          return;
        }
        PanelManager::instance().requestUpdateOnly();
        PanelManager::instance().requestRedraw();
      });
    }
  } else {
    m_progressTimer.stop();
  }

  refresh(renderer);
}

void MediaTab::onFrameTick(float deltaMs, Renderer& /*renderer*/) {
  if (!m_active || !m_showVisualizer) {
    return;
  }

  if (m_visualizerSpectrum != nullptr) {
    if (m_spectrum != nullptr
        && m_spectrumListenerId != 0
        && (!m_spectrum->idle() || !m_visualizerSpectrum->converged())) {
      m_visualizerSpectrum->setValues(m_spectrum->values(m_spectrumListenerId));
    }

    m_visualizerSpectrum->advance(deltaMs, m_spectrum != nullptr && !m_spectrum->idle());
  }
}

void MediaTab::setActive(bool active) {
  const bool becameActive = active && !m_active;
  m_active = active;
  updateSpectrumSubscription();
  if (!active) {
    m_progressTimer.stop();
    m_positionSampleAt = {};
    m_positionTrackSignature.clear();
    m_progressSettleUntil = {};
    m_nextRealtimeUpdateAt = {};
    m_lastRealtimeMprisPollAt = {};
  }
  if (becameActive && m_mpris != nullptr) {
    m_positionSampleAt = {};
  }
}

void MediaTab::onClose() {
  m_progressTimer.stop();
  if (m_spectrum != nullptr && m_spectrumListenerId != 0) {
    m_spectrum->removeChangeListener(m_spectrumListenerId);
    m_spectrumListenerId = 0;
  }
  m_active = false;
  m_rootLayout = nullptr;
  m_visualizerColumn = nullptr;
  m_visualizerBody = nullptr;
  m_visualizerSpectrum = nullptr;
  m_toggleVisualizerButton = nullptr;
  m_artwork = nullptr;
  m_artworkRow = nullptr;
  m_playerMenuButton = nullptr;
  if (m_playerMenuPopup != nullptr) {
    PanelManager::instance().clearActivePopup();
    m_playerMenuPopup->close();
  }
  m_playerMenuOpen = false;
  m_trackTitle = nullptr;
  m_trackArtist = nullptr;
  m_trackAlbum = nullptr;
  m_elapsed = nullptr;
  m_duration = nullptr;
  m_progressSlider = nullptr;
  m_prevButton = nullptr;
  m_playPauseButton = nullptr;
  m_nextButton = nullptr;
  m_repeatButton = nullptr;
  m_shuffleButton = nullptr;
  m_lastArtPath.clear();
  m_lastBusName.clear();
  m_lastPlaybackStatus.clear();
  m_lastLoopStatus.clear();
  m_playerBusNames.clear();
  m_lastActiveSnapshot.reset();
  m_pendingSeekBusName.clear();
  m_pendingSeekUs = -1;
  m_progressSettleUntil = {};
  m_positionTrackSignature.clear();
  m_nextRealtimeUpdateAt = {};
  m_lastRealtimeMprisPollAt = {};
}

bool MediaTab::dismissTransientUi() {
  if (m_playerMenuPopup == nullptr || !m_playerMenuPopup->isOpen()) {
    return false;
  }
  m_playerMenuPopup->close();
  PanelManager::instance().clearActivePopup();
  return true;
}

void MediaTab::clearArt(Renderer& renderer) {
  if (m_artwork != nullptr) {
    m_artwork->clear(renderer);
  }
}

void MediaTab::commitPendingSeek(double valueSeconds) {
  if (m_mpris == nullptr) {
    return;
  }

  const auto targetUs = static_cast<std::int64_t>(std::llround(valueSeconds * 1000000.0));
  const auto now = std::chrono::steady_clock::now();
  m_positionUs = targetUs;
  m_positionSampleAt = now;
  const auto active = m_mpris->activePlayer();
  const std::string seekBusName =
      active.has_value() ? active->busName : (!m_positionBusName.empty() ? m_positionBusName : std::string{});
  m_pendingSeekBusName = seekBusName;
  m_pendingSeekUs = targetUs;
  m_pendingSeekUntil = now + kPendingSeekTimeout;
  m_progressSettleUntil = now + kProgressSettleHold;

  const std::weak_ptr<void> aliveGuard = m_aliveGuard;
  DeferredCall::callLater([this, aliveGuard, seekBusName, targetUs] {
    if (aliveGuard.expired() || m_mpris == nullptr) {
      return;
    }
    if (!seekBusName.empty()) {
      m_mpris->setPosition(seekBusName, targetUs);
    } else {
      m_mpris->setPositionActive(targetUs);
    }
    PanelManager::instance().refresh();
  });
}

void MediaTab::refresh(Renderer& renderer) {
  std::vector<MprisPlayerInfo> players;
  std::optional<MprisPlayerInfo> active;
  const auto now = std::chrono::steady_clock::now();
  if (m_mpris != nullptr) {
    players = m_mpris->listPlayers();
    active = m_mpris->activePlayer();
    kLog.debug(
        "media tab refresh initial players={} active={} active_bus=\"{}\"", players.size(), active.has_value(),
        active.has_value() ? active->busName : std::string{}
    );
  }

  if (!active.has_value() && m_lastActiveSnapshot.has_value() && now - m_lastActiveSeenAt <= kNoActivePlayerGrace) {
    // Keep last player briefly to hide transient MPRIS discovery gaps.
    active = m_lastActiveSnapshot;
  }

  if (m_playerMenuButton != nullptr) {
    const auto pinnedBusName = m_mpris != nullptr ? m_mpris->pinnedPlayerPreference() : std::nullopt;
    std::vector<std::string> playerBusNames;
    playerBusNames.reserve(players.size());
    std::vector<ContextMenuControlEntry> entries;
    entries.reserve(players.size() + 1);
    entries.push_back(
        {.id = 0,
         .label = i18n::tr("control-center.media.active-player"),
         .enabled = true,
         .separator = false,
         .hasSubmenu = false}
    );

    for (std::size_t i = 0; i < players.size(); ++i) {
      const auto& player = players[i];
      playerBusNames.push_back(player.busName);
      const bool selected = pinnedBusName.has_value() && player.busName == *pinnedBusName;
      const std::string label = (selected ? "• " : "") + (player.identity.empty() ? player.busName : player.identity);
      entries.push_back(
          {.id = static_cast<std::int32_t>(i + 1),
           .label = label,
           .enabled = true,
           .separator = false,
           .hasSubmenu = false}
      );
    }

    m_playerBusNames = std::move(playerBusNames);
    m_playerMenuButton->setEnabled(!m_playerBusNames.empty());
    m_playerMenuButton->setVisible(!m_playerBusNames.empty());
    if (m_playerBusNames.empty() && m_playerMenuPopup != nullptr && m_playerMenuPopup->isOpen()) {
      m_playerMenuPopup->close();
      PanelManager::instance().clearActivePopup();
    }
  }

  if (m_trackTitle == nullptr
      || m_trackArtist == nullptr
      || m_progressSlider == nullptr
      || m_playPauseButton == nullptr
      || m_repeatButton == nullptr
      || m_shuffleButton == nullptr) {
    return;
  }

  if (active.has_value()) {
    const auto& player = *active;
    m_lastActiveSnapshot = player;
    m_lastActiveSeenAt = now;
    const std::string trackSignature = std::format(
        "{}\n{}\n{}\n{}\n{}", player.trackId, player.title, joinArtists(player.artists), player.album, player.sourceUrl
    );
    std::int64_t livePositionUs = player.positionUs;
    if (player.lengthUs > 0) {
      livePositionUs = std::clamp<std::int64_t>(livePositionUs, 0, player.lengthUs);
    } else {
      livePositionUs = std::max<std::int64_t>(0, livePositionUs);
    }

    // A new track ends a seek still waiting on the previous one, and the hold after it, so the bar starts at 0:00.
    if (m_positionBusName == player.busName
        && !m_positionTrackSignature.empty()
        && m_positionTrackSignature != trackSignature) {
      m_pendingSeekBusName.clear();
      m_pendingSeekUs = -1;
      m_progressSettleUntil = {};
    }
    const bool pendingMatchesPlayer = m_pendingSeekBusName.empty() || m_pendingSeekBusName == player.busName;
    const bool seekArrived = pendingMatchesPlayer
        && m_pendingSeekUs >= 0
        && std::llabs(livePositionUs - m_pendingSeekUs) <= kSeekArrivedToleranceUs
        && (m_pendingSeekUs <= kSeekNearZeroUs
            || livePositionUs > kSeekNearZeroUs
            || livePositionUs >= m_pendingSeekUs - kSeekArrivedToleranceUs);
    const bool seekPending = pendingMatchesPlayer && m_pendingSeekUs >= 0 && !seekArrived && now < m_pendingSeekUntil;
    const bool withinProgressSettle =
        m_progressSettleUntil != std::chrono::steady_clock::time_point{} && now < m_progressSettleUntil;
    const bool sameDisplayedTrack = m_positionBusName == player.busName && m_positionTrackSignature == trackSignature;
    const bool withinTransientRegressionWindow = m_positionSampleAt != std::chrono::steady_clock::time_point{}
        && now - m_positionSampleAt <= kTransientPositionRegressionWindow;
    const bool preserveDisplayedPosition = !seekPending
        && sameDisplayedTrack
        && m_lastPlaybackStatus == "Playing"
        && player.playbackStatus == "Playing"
        && m_positionUs >= kTransientPositionRegressionFloorUs
        && livePositionUs <= kTransientPositionRegressionCeilingUs
        && livePositionUs + kTransientPositionRegressionDeltaUs < m_positionUs
        && withinTransientRegressionWindow;
    if (preserveDisplayedPosition) {
      livePositionUs = m_positionUs;
    }

    std::int64_t displayPositionUs = livePositionUs;
    if (seekPending) {
      displayPositionUs = m_pendingSeekUs;
    } else if (
        (withinProgressSettle && livePositionUs + kTransientPositionRegressionDeltaUs < m_positionUs)
        || preserveDisplayedPosition
    ) {
      displayPositionUs = m_positionUs;
    }

    const bool samePlayerAsDisplayed = m_positionBusName == player.busName || m_pendingSeekBusName == player.busName;

    m_positionBusName = player.busName;
    m_positionTrackId = player.trackId;
    m_positionTrackSignature = trackSignature;
    m_positionUs = displayPositionUs;
    m_positionSampleAt = now;

    if (seekArrived) {
      m_pendingSeekBusName.clear();
      m_pendingSeekUs = -1;
    }

    m_trackTitle->setText(player.title.empty() ? player.identity : player.title);
    m_trackArtist->setText(joinArtists(player.artists).empty() ? player.identity : joinArtists(player.artists));
    if (m_trackAlbum != nullptr) {
      m_trackAlbum->setText(player.album);
      m_trackAlbum->setVisible(!player.album.empty());
    }

    const std::string resolvedArtUrl = effectiveArtUrl(player);
    const std::string artPath = resolveArtworkSource(
        m_httpClient, m_pendingArtDownloads, resolvedArtUrl,
        [this] {
          m_lastArtPath.clear();
          PanelManager::instance().refresh();
        },
        m_aliveGuard
    );

    if (m_artwork != nullptr && !resolvedArtUrl.empty() && resolvedArtUrl != m_lastArtPath) {
      if (artPath.empty()) {
        kLog.debug("artwork unresolved url=\"{}\"", resolvedArtUrl);
        clearArt(renderer);
      } else {
        kLog.debug(R"(artwork requested url="{}" path="{}")", resolvedArtUrl, artPath);
        m_artwork->setSourceFile(
            renderer, artPath,
            {.targetSize = mediaTabArtDecodeSize(contentScale()), .mipmap = true, .centerSquareCrop = true}
        );
        PanelManager::instance().requestLayout();
      }

      // Only lock this URL once the art resolved to a source; otherwise keep retrying while the download catches up.
      m_lastArtPath = artPath.empty() ? std::string{} : resolvedArtUrl;
    } else if (m_artwork != nullptr && resolvedArtUrl.empty()) {
      clearArt(renderer);
      m_lastArtPath.clear();
    }

    std::int64_t trackLengthUs = player.lengthUs;
    if (trackLengthUs > 0) {
      m_lastTrackLengthUs = trackLengthUs;
    } else if (m_lastTrackLengthUs > 0 && samePlayerAsDisplayed) {
      trackLengthUs = m_lastTrackLengthUs;
    }
    const bool progressInteracting = m_progressSlider->dragging() || seekPending || withinProgressSettle;
    const bool progressEnabled = player.canSeek && (trackLengthUs > 0 || progressInteracting);

    m_syncingProgress = true;
    m_progressSlider->setEnabled(progressEnabled);
    if (trackLengthUs > 0) {
      m_progressSlider->setRange(0.0, static_cast<double>(trackLengthUs) / 1000000.0);
    }
    if (!m_progressSlider->dragging()) {
      const double sliderMax = m_progressSlider->maxValue();
      const double nextValue =
          sliderMax > 0.0 ? std::clamp(static_cast<double>(displayPositionUs) / 1000000.0, 0.0, sliderMax) : 0.0;
      m_progressSlider->setValue(nextValue);
    }
    m_syncingProgress = false;

    m_elapsed->setText(formatClockTime(static_cast<std::int64_t>(m_progressSlider->value())));
    m_duration->setText(trackLengthUs > 0 ? formatClockTime(trackLengthUs / 1000000) : "—");
    m_playPauseButton->setEnabled(
        player.canControl && (player.playbackStatus == "Playing" ? player.canPause : player.canPlay)
    );
    m_shuffleButton->setEnabled(player.canControl);
    m_repeatButton->setEnabled(player.canControl);
    m_playPauseButton->setGlyph(playPauseGlyph(player.playbackStatus));
    m_playPauseButton->setVariant(ButtonVariant::Primary);
    if (m_prevButton != nullptr) {
      m_prevButton->setEnabled(player.canGoPrevious);
    }
    if (m_nextButton != nullptr) {
      m_nextButton->setEnabled(player.canGoNext);
    }
    m_repeatButton->setGlyph(repeatGlyph(player.loopStatus));
    m_repeatButton->setVariant(toggleVariant(player.loopStatus != "None"));
    m_shuffleButton->setVariant(toggleVariant(player.shuffle));

    m_lastBusName = player.busName;
    m_lastPlaybackStatus = player.playbackStatus;
    m_lastLoopStatus = player.loopStatus;
    m_lastShuffle = player.shuffle;
    return;
  }

  m_pendingSeekBusName.clear();
  m_pendingSeekUs = -1;
  m_progressSettleUntil = {};
  m_lastActiveSnapshot.reset();
  m_positionBusName.clear();
  m_positionTrackId.clear();
  m_positionTrackSignature.clear();
  m_positionUs = 0;
  m_lastTrackLengthUs = 0;
  m_positionSampleAt = {};
  m_trackTitle->setText(i18n::tr("control-center.media.nothing-playing"));
  m_trackArtist->setText(i18n::tr("control-center.media.start-playback"));
  if (m_trackAlbum != nullptr) {
    m_trackAlbum->setText("");
    m_trackAlbum->setVisible(false);
  }
  clearArt(renderer);
  m_lastArtPath.clear();
  m_syncingProgress = true;
  m_progressSlider->setEnabled(false);
  m_progressSlider->setRange(0.0F, 100.0F);
  m_progressSlider->setValue(0.0F);
  m_syncingProgress = false;
  m_elapsed->setText("—");
  m_duration->setText("—");
  m_playPauseButton->setEnabled(false);
  m_repeatButton->setEnabled(false);
  m_shuffleButton->setEnabled(false);
  m_playPauseButton->setGlyph("media-play");
  if (m_prevButton != nullptr) {
    m_prevButton->setEnabled(false);
  }
  if (m_nextButton != nullptr) {
    m_nextButton->setEnabled(false);
  }
  m_repeatButton->setGlyph("repeat");
  m_repeatButton->setVariant(ButtonVariant::Ghost);
  m_shuffleButton->setVariant(ButtonVariant::Ghost);
  m_lastBusName.clear();
  m_lastPlaybackStatus.clear();
  m_lastLoopStatus.clear();
  m_lastShuffle = false;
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
  if (m_visualizerColumn != nullptr) {
    m_visualizerColumn->setVisible(m_showVisualizer);
  }
  updateSpectrumSubscription();
}

void MediaTab::updateSpectrumSubscription() {
  if (m_spectrum == nullptr) {
    return;
  }
  const bool shouldSubscribe = m_active && m_showVisualizer;
  if (shouldSubscribe && m_spectrumListenerId == 0) {
    m_spectrumListenerId = m_spectrum->addChangeListener(kVisualizerBandCount, [this] {
      if (!m_active || !m_showVisualizer || m_spectrum->idle()) {
        return;
      }
      PanelManager::instance().requestFrameTick();
    });
  } else if (!shouldSubscribe && m_spectrumListenerId != 0) {
    m_spectrum->removeChangeListener(m_spectrumListenerId);
    m_spectrumListenerId = 0;
  }
}
