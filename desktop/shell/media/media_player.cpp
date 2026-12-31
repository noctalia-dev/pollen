#include "shell/media/media_player.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "dbus/mpris/mpris_art.h"
#include "i18n/i18n.h"
#include "net/http_client.h"
#include "pipewire/pipewire_spectrum.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "shell/visuals/audio_visualizer.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog{"media_player"};

  constexpr float kArtworkSize = Style::controlHeightLg * 4 + Style::spaceMd;
  constexpr float kControlSize = Style::controlHeightLg;
  constexpr float kPlaySize = kControlSize + Style::spaceMd;
  constexpr float kSliderThumbSize = Style::sliderThumbSize * 0.75F;
  constexpr float kSliderTrackHeight = Style::sliderTrackHeight * 2.0F / 3.0F;
  constexpr float kSeekBarHeight = kSliderThumbSize + 2 * Style::spaceXs;
  constexpr float kVisualizerAlpha = 0.6F;
  constexpr float kPanelVisualizerAlpha = 0.4F;
  // Keeps the controls clear of the wave's base.
  constexpr float kControlsLift = Style::spaceLg;
  // Height of everything under the artwork and track.
  constexpr float kTransportHeight = Style::spaceMd + kPlaySize + kControlsLift;
  // Room for title, artist, album and timeline under the artwork, so the size does not change between tracks.
  constexpr float kVerticalTrackHeight =
      (2 * Style::fontSizeHeader + Style::fontSizeTitle + Style::fontSizeCaption) * 1.5F
      + 3 * Style::spaceSm
      + kSeekBarHeight;
  constexpr float kControlsWidth = 4 * kControlSize + kPlaySize + 4 * Style::spaceMd;

  // Steps keep a widget that is being resized from decoding the artwork again for every pixel.
  int artworkDecodeSize(float scale) {
    constexpr int kStep = 64;
    return static_cast<int>(std::ceil(kArtworkSize * scale / kStep)) * kStep;
  }

  constexpr auto kNoActivePlayerGrace = std::chrono::milliseconds(2000);
  constexpr auto kRegressionWindow = std::chrono::milliseconds(1500);
  constexpr std::int64_t kRegressionFloorUs = 5'000'000;
  constexpr std::int64_t kRegressionCeilingUs = 1'500'000;
  constexpr std::int64_t kRegressionDeltaUs = 5'000'000;
  constexpr std::int64_t kSeekArrivedToleranceUs = 1'500'000;
  constexpr std::int64_t kSeekNearZeroUs = 2'000'000;
  constexpr auto kProgressSettleHold = std::chrono::milliseconds(2500);
  constexpr auto kPendingSeekTimeout = std::chrono::milliseconds(5000);

  bool isPlaying(const MprisPlayerInfo& player) { return player.playbackStatus == "Playing"; }

} // namespace

MediaPlayer::MediaPlayer(MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, Host host)
    : m_mpris(mpris), m_httpClient(httpClient), m_spectrum(spectrum), m_host(std::move(host)) {}

MediaPlayer::~MediaPlayer() {
  // The host may already have destroyed the tree.
  m_view = {};
  reset();
}

std::unique_ptr<Flex> MediaPlayer::create(float scale, Presentation presentation) {
  m_scale = scale;
  m_presentation = presentation;
  auto root = ui::column({.out = &m_view.root, .align = FlexAlign::Stretch});

  auto visualizer = std::make_unique<AudioVisualizer>();
  visualizer->setWave(true);
  visualizer->setMirrored(presentation == Presentation::Panel);
  visualizer->setValues(std::vector<float>(kAudioSpectrumWaveBands, 0.0F));
  visualizer->tick(0.0F);
  visualizer->setOpacity(0.0F);
  visualizer->setVisible(false);
  visualizer->setParticipatesInLayout(false);
  visualizer->setHitTestVisible(false);
  visualizer->setZIndex(-1);
  m_view.visualizer = static_cast<AudioVisualizer*>(root->addChild(std::move(visualizer)));

  root->addChild(
      ui::row(
          {.out = &m_view.header, .align = FlexAlign::Center, .flexGrow = 1.0F},
          ui::row(
              {.out = &m_view.artworkFrame,
               .align = FlexAlign::Center,
               .justify = FlexJustify::Center,
               .fill = colorSpecFromRole(ColorRole::SurfaceContainer)},
              ui::glyph(
                  {.out = &m_view.artworkGlyph,
                   .glyph = "music",
                   .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
              ),
              ui::image({
                  .out = &m_view.artwork,
                  .fit = ImageFit::Cover,
                  .configure =
                      [this](Image& image) {
                        image.setParticipatesInLayout(false);
                        image.setAsyncReadyCallback([this, &image] {
                          if (image.loadState() == ImageLoadState::Failed) {
                            kLog.warn(R"(artwork load failed path="{}")", image.sourcePath());
                          }
                          m_host.requestLayout();
                        });
                      },
              })
          ),
          ui::column(
              {.out = &m_view.track, .align = FlexAlign::Stretch, .flexGrow = 1.0F},
              ui::column(
                  {.out = &m_view.names, .align = FlexAlign::Stretch, .justify = FlexJustify::Center, .flexGrow = 1.0F},
                  ui::label(
                      {.out = &m_view.title,
                       .text = i18n::tr("control-center.media.nothing-playing"),
                       .font = {.weight = FontWeight::Bold},
                       .maxLines = 1}
                  ),
                  ui::label(
                      {.out = &m_view.artist, .text = i18n::tr("control-center.media.start-playback"), .maxLines = 1}
                  ),
                  ui::label(
                      {.out = &m_view.album,
                       .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                       .maxLines = 1,
                       .visible = false}
                  )
              ),
              ui::column(
                  {.align = FlexAlign::Stretch},
                  ui::slider({
                      .out = &m_view.progress,
                      .minValue = 0.0F,
                      .maxValue = 100.0F,
                      .step = 1.0F,
                      .wheelAdjustEnabled = false,
                      .onValueChanged =
                          [this](double seconds) {
                            if (!m_syncingProgress) {
                              holdSeek(seconds);
                            }
                          },
                      .onDragEnd = [this] { commitSeek(); },
                  }),
                  ui::row(
                      {.justify = FlexJustify::SpaceBetween}, ui::label({.out = &m_view.elapsed}),
                      ui::label({.out = &m_view.duration})
                  )
              )
          )
      )
  );
  if (m_presentation == Presentation::Panel) {
    m_view.track->addChild(createControls());
  } else {
    root->addChild(createControls());
  }
  for (auto* label : {m_view.title, m_view.artist, m_view.album}) {
    scrollOnHover(*label);
  }
  applyScale();
  setVertical(m_vertical);
  syncVisualizer();
  return root;
}

// Cut-off text ends in an ellipsis at rest, which the label's own hover-only scrolling does not draw.
void MediaPlayer::scrollOnHover(Label& label) {
  const auto scroll = [this, &label](bool enabled) {
    label.setAutoScroll(enabled);
    label.setHitTestVisible(true);
    m_host.requestLayout();
  };
  label.setHitTestVisible(true);
  label.setOnEnter([scroll](const InputArea::PointerData&) { scroll(true); });
  label.setOnLeave([scroll] { scroll(false); });
}

std::unique_ptr<Flex> MediaPlayer::createControls() {
  return ui::row(
      {.out = &m_view.controls, .align = FlexAlign::Center, .justify = FlexJustify::Center, .fillWidth = true},
      controlButton(
          &m_view.shuffle, "shuffle",
          [](MprisService& mpris) { mpris.setShuffleActive(!mpris.shuffleActive().value_or(false)); }
      ),
      controlButton(&m_view.previous, "media-prev", [](MprisService& mpris) { mpris.previousActive(); }),
      controlButton(&m_view.play, "media-play", [](MprisService& mpris) { mpris.playPauseActive(); }),
      controlButton(&m_view.next, "media-next", [](MprisService& mpris) { mpris.nextActive(); }),
      controlButton(&m_view.repeat, "repeat", [](MprisService& mpris) {
        const auto current = mpris.loopStatusActive().value_or("None");
        mpris.setLoopStatusActive(current == "None" ? "Playlist" : current == "Playlist" ? "Track" : "None");
      })
  );
}

std::unique_ptr<Button>
MediaPlayer::controlButton(Button** out, std::string_view glyph, std::function<void(MprisService&)> action) {
  auto button = ui::button({
      .out = out,
      .glyph = std::string(glyph),
      .variant = out == &m_view.play ? ButtonVariant::Primary : ButtonVariant::Ghost,
      .onClick = [this, action = std::move(action)] { defer(action); },
  });
  if (m_presentation == Presentation::Panel && (out == &m_view.previous || out == &m_view.next)) {
    button->setCustomPalette(Button::surfacePalette(colorSpecFromRole(ColorRole::SurfaceContainer)));
  }
  return button;
}

LayoutSize MediaPlayer::naturalSize(bool vertical) {
  if (vertical) {
    return {
        std::max(kArtworkSize, kControlsWidth), kArtworkSize + Style::spaceLg + kVerticalTrackHeight + kTransportHeight
    };
  }
  return {2.75F * kArtworkSize, kArtworkSize + kTransportHeight};
}

void MediaPlayer::setScale(float scale) {
  if (scale == m_scale) {
    return;
  }
  if (artworkDecodeSize(scale) != artworkDecodeSize(m_scale)) {
    m_artUrl.clear();
  }
  m_scale = scale;
  if (m_view.root != nullptr) {
    applyScale();
  }
}

void MediaPlayer::applyScale() {
  const bool panel = m_presentation == Presentation::Panel;
  m_view.root->setGap(Style::spaceMd * m_scale);
  m_view.root->setPadding(0.0F, 0.0F, panel ? 0.0F : kControlsLift * m_scale, 0.0F);
  m_view.header->setGap(Style::spaceLg * m_scale);
  m_view.artworkFrame->setStyleRadius(Style::radiusXl, m_scale);
  m_view.artworkGlyph->setGlyphSize(Style::baseGlyphSize * 3 * m_scale);
  m_view.artwork->setStyleRadius(Style::radiusXl, m_scale);
  m_view.track->setGap(Style::spaceSm * m_scale);
  m_view.names->setGap((panel ? Style::spaceXs : Style::spaceSm) * m_scale);
  m_view.title->setFontSize(Style::fontSizeHeader * m_scale);
  m_view.artist->setFontSize((panel ? Style::fontSizeTitle : Style::fontSizeHeader) * m_scale);
  m_view.album->setFontSize((panel ? Style::fontSizeBody : Style::fontSizeTitle) * m_scale);
  m_view.progress->setTrackHeight(kSliderTrackHeight * m_scale);
  m_view.progress->setThumbSize((m_badApple ? kSeekBarHeight : kSliderThumbSize) * m_scale);
  m_view.progress->setControlHeight(kSeekBarHeight * m_scale);
  m_view.elapsed->setFontSize(Style::fontSizeCaption * m_scale);
  m_view.duration->setFontSize(Style::fontSizeCaption * m_scale);
  m_view.controls->setGap((panel ? Style::spaceSm : Style::spaceMd) * m_scale);
  for (auto* button : {m_view.shuffle, m_view.previous, m_view.play, m_view.next, m_view.repeat}) {
    const bool primary = button == m_view.play;
    const float size = (primary && !panel ? kPlaySize : kControlSize) * m_scale;
    button->setMinWidth(size);
    button->setMinHeight(size);
    button->setGlyphSize(Style::baseGlyphSize * (primary ? 1.5F : 1.25F) * m_scale);
    button->setPadding(Style::spaceSm * m_scale);
    button->setStyleRadius(panel ? Style::radiusLg * m_scale : size / 2);
  }
}

void MediaPlayer::setVertical(bool vertical) {
  m_vertical = vertical;
  if (m_view.root == nullptr) {
    return;
  }
  m_view.header->setDirection(vertical ? FlexDirection::Vertical : FlexDirection::Horizontal);
  for (auto* label : {m_view.title, m_view.artist, m_view.album}) {
    label->setTextAlign(vertical ? TextAlign::Center : TextAlign::Start);
  }
}

std::vector<Label*> MediaPlayer::labels() const {
  return {m_view.title, m_view.artist, m_view.album, m_view.elapsed, m_view.duration};
}

void MediaPlayer::setTextColor(const ColorSpec& color) {
  for (auto* label : labels()) {
    label->setColor(color);
  }
}

void MediaPlayer::setTextShadow(bool shadow) {
  for (auto* label : labels()) {
    if (shadow) {
      label->setShadow(colorSpecFromRole(ColorRole::Shadow, 0.3F), Style::textShadowOffsetX, Style::textShadowOffsetY);
    } else {
      label->clearShadow();
    }
  }
}

void MediaPlayer::reset() {
  setActive(false);
  m_view = {};
  m_visualizerShown = false;
  m_badApple = false;
  m_displayed = {};
  m_seek.reset();
  m_artUrl.clear();
  m_artPath.clear();
  m_lastPlayer.reset();
}

void MediaPlayer::layout(Renderer& renderer, float width, float height) {
  if (m_view.root == nullptr) {
    return;
  }
  const float trackHeight = kVerticalTrackHeight * m_scale;
  const bool panel = m_presentation == Presentation::Panel;
  const float below = kTransportHeight * m_scale + (m_vertical ? trackHeight + Style::spaceLg * m_scale : 0.0F);
  // The panel shares one row between the cover and the controls. Shrink the cover first on narrow outputs.
  constexpr float panelControlsWidth = 5 * kControlSize + 4 * Style::spaceSm;
  const float available =
      panel ? std::min(height, width - (panelControlsWidth + Style::spaceLg) * m_scale) : height - below;
  const float side = std::clamp(available, 2 * Style::controlHeight * m_scale, kArtworkSize * m_scale);
  m_view.artworkFrame->setSize(side, side);
  m_view.artwork->setSize(side, side);
  if (m_vertical) {
    m_view.track->setSize(width, trackHeight);
  } else {
    m_view.track->setSize(m_view.track->width(), panel ? height : side);
  }
  m_view.root->setSize(width, height);
  m_view.root->layout(renderer);
  m_view.artwork->layout(renderer);
}

void MediaPlayer::placeVisualizer(float x, float bottom, float width) {
  if (m_view.root == nullptr) {
    return;
  }
  // Let peaks rise behind the controls and cover, stopping below the timeline.
  const float inset = m_presentation == Presentation::Panel ? kControlSize : kPlaySize + kControlsLift;
  const float top = std::max(0.0F, m_view.root->height() - inset * m_scale);
  m_view.visualizer->setPosition(x, top);
  m_view.visualizer->setSize(std::max(0.0F, width), std::max(0.0F, bottom - top));
}

void MediaPlayer::update(Renderer& renderer) {
  if (!m_active || m_view.root == nullptr) {
    return;
  }
  syncVisualizer();
  pullSpectrum();

  const auto now = Clock::now();
  auto active = m_mpris != nullptr ? m_mpris->activePlayer() : std::nullopt;
  // Bridge brief discovery gaps. Even a paused player needs a tick to clear the view after it exits.
  const bool inGrace = !active && m_lastPlayer && now - m_lastPlayerSeenAt < kNoActivePlayerGrace;
  if (!inGrace) {
    m_lastPlayer = std::move(active);
    m_lastPlayerSeenAt = now;
  }
  const auto& player = m_lastPlayer;
  setBadApple(player && StringUtils::containsInsensitive(player->title, "bad apple"));
  if (player) {
    showPlayer(renderer, *player, now);
  } else {
    showIdle(renderer);
  }

  if (inGrace || (player && isPlaying(*player)) || m_seek || now < m_settleUntil) {
    if (!m_progressTimer.active()) {
      m_progressTimer.startRepeating(std::chrono::milliseconds(1000), [this] { m_host.advance(); });
    }
  } else {
    m_progressTimer.stop();
  }
}

void MediaPlayer::showPlayer(Renderer& renderer, const MprisPlayerInfo& player, Clock::time_point now) {
  const auto artists = mpris::joinArtists(player.artists);
  m_view.title->setText(player.title.empty() ? player.identity : player.title);
  m_view.artist->setText(artists.empty() ? player.identity : artists);
  m_view.album->setText(player.album);
  m_view.album->setVisible(!player.album.empty());

  showArtwork(renderer, player);
  showProgress(player, now);

  const bool playing = isPlaying(player);
  m_view.play->setEnabled(player.canControl && (playing ? player.canPause : player.canPlay));
  m_view.play->setGlyph(playing ? "media-pause" : "media-play");
  m_view.previous->setEnabled(player.canGoPrevious);
  m_view.next->setEnabled(player.canGoNext);
  m_view.shuffle->setEnabled(player.canControl);
  m_view.shuffle->setSelected(player.shuffle);
  m_view.repeat->setEnabled(player.canControl);
  m_view.repeat->setGlyph(player.loopStatus == "Track" ? "repeat-once" : "repeat");
  m_view.repeat->setSelected(player.loopStatus != "None");
}

void MediaPlayer::showArtwork(Renderer& renderer, const MprisPlayerInfo& player) {
  const std::string url = mpris::effectiveArtUrl(player);
  if (url.empty()) {
    m_view.artwork->clear(renderer);
    m_artUrl.clear();
    m_artPath.clear();
    return;
  }
  if (url == m_artUrl) {
    return;
  }
  const std::string path =
      mpris::resolveArtworkSource(m_httpClient, m_pendingArtDownloads, url, [this] { m_host.refresh(); }, m_lifetime);
  if (path.empty()) {
    // Leave the URL unset so every update retries until the download lands.
    m_view.artwork->clear(renderer);
    m_artUrl.clear();
    m_artPath.clear();
    return;
  }
  m_view.artwork->setSourceFile(
      renderer, path, {.targetSize = artworkDecodeSize(m_scale), .mipmap = true, .centerSquareCrop = true}
  );
  m_artUrl = url;
  m_artPath = path;
  m_host.requestLayout();
}

void MediaPlayer::showProgress(const MprisPlayerInfo& player, Clock::time_point now) {
  const std::string signature = std::format(
      "{}\n{}\n{}\n{}\n{}", player.trackId, player.title, mpris::joinArtists(player.artists), player.album,
      player.sourceUrl
  );
  std::int64_t liveUs = std::max<std::int64_t>(0, player.positionUs);
  if (player.lengthUs > 0) {
    liveUs = std::min(liveUs, player.lengthUs);
  }

  const bool sameTrack = m_displayed.busName == player.busName && m_displayed.trackSignature == signature;
  // A new track ends a seek still waiting on the previous one, and the hold after it, so the bar starts at 0:00.
  if (m_displayed.busName == player.busName
      && !m_displayed.trackSignature.empty()
      && m_displayed.trackSignature != signature) {
    m_seek.reset();
    m_settleUntil = {};
  }
  if (m_seek) {
    const auto target = m_seek->targetUs;
    const bool forPlayer = m_seek->busName.empty() || m_seek->busName == player.busName;
    const bool arrived = forPlayer
        && std::llabs(liveUs - target) <= kSeekArrivedToleranceUs
        && (target <= kSeekNearZeroUs || liveUs > kSeekNearZeroUs || liveUs >= target - kSeekArrivedToleranceUs);
    if (arrived || !forPlayer || now >= m_seek->until) {
      m_seek.reset();
    }
  }

  const bool settling = now < m_settleUntil;
  // Some players briefly report the start of the track while they keep playing.
  const bool regressed = sameTrack
      && m_displayed.playbackStatus == "Playing"
      && isPlaying(player)
      && m_displayed.positionUs >= kRegressionFloorUs
      && liveUs <= kRegressionCeilingUs
      && now - m_displayed.sampledAt <= kRegressionWindow;
  std::int64_t shownUs = liveUs;
  if (m_seek) {
    shownUs = m_seek->targetUs;
  } else if ((settling || regressed) && liveUs + kRegressionDeltaUs < m_displayed.positionUs) {
    shownUs = m_displayed.positionUs;
  }

  const std::int64_t lengthUs = player.lengthUs > 0 ? player.lengthUs : sameTrack ? m_displayed.lengthUs : 0;
  m_displayed = {
      .busName = player.busName,
      .trackSignature = signature,
      .playbackStatus = player.playbackStatus,
      .positionUs = shownUs,
      .lengthUs = lengthUs,
      .sampledAt = now,
  };

  auto& slider = *m_view.progress;
  m_syncingProgress = true;
  // Streams have no length: the bar stays empty while the elapsed time keeps counting.
  const double length = static_cast<double>(lengthUs) / 1'000'000.0;
  slider.setEnabled(player.canSeek && lengthUs > 0);
  slider.setRange(0.0, lengthUs > 0 ? length : 100.0);
  if (!slider.dragging()) {
    slider.setValue(std::min(static_cast<double>(shownUs) / 1'000'000.0, length));
  }
  m_syncingProgress = false;
  m_view.elapsed->setText(
      formatClockTime(slider.dragging() ? static_cast<std::int64_t>(slider.value()) : shownUs / 1'000'000)
  );
  m_view.duration->setText(lengthUs > 0 ? formatClockTime(lengthUs / 1'000'000) : "—");
}

void MediaPlayer::showIdle(Renderer& renderer) {
  m_displayed = {};
  m_seek.reset();
  m_settleUntil = {};
  m_artUrl.clear();
  m_artPath.clear();
  m_view.artwork->clear(renderer);
  m_view.title->setText(i18n::tr("control-center.media.nothing-playing"));
  m_view.artist->setText(i18n::tr("control-center.media.start-playback"));
  m_view.album->setVisible(false);
  m_syncingProgress = true;
  m_view.progress->setEnabled(false);
  m_view.progress->setRange(0.0F, 100.0F);
  m_view.progress->setValue(0.0F);
  m_syncingProgress = false;
  m_view.elapsed->setText("—");
  m_view.duration->setText("—");
  for (auto* button : {m_view.shuffle, m_view.previous, m_view.play, m_view.next, m_view.repeat}) {
    button->setEnabled(false);
    button->setSelected(false);
  }
  m_view.play->setGlyph("media-play");
  m_view.repeat->setGlyph("repeat");
}

void MediaPlayer::defer(std::function<void(MprisService&)> action) {
  DeferredCall::callLater([this, lifetime = std::weak_ptr<void>(m_lifetime), action = std::move(action)] {
    if (lifetime.expired() || m_mpris == nullptr) {
      return;
    }
    action(*m_mpris);
    m_host.refresh();
  });
}

void MediaPlayer::holdSeek(double seconds) {
  const auto now = Clock::now();
  const auto active = m_mpris != nullptr ? m_mpris->activePlayer() : std::nullopt;
  m_seek = Seek{
      .busName = active ? active->busName : m_displayed.busName,
      .targetUs = std::llround(seconds * 1'000'000.0),
      .until = now + kPendingSeekTimeout,
  };
  m_displayed.positionUs = m_seek->targetUs;
  m_displayed.sampledAt = now;
  m_settleUntil = now + kProgressSettleHold;
}

void MediaPlayer::commitSeek() {
  if (m_view.progress == nullptr) {
    return;
  }
  holdSeek(m_view.progress->value());
  defer([busName = m_seek->busName, targetUs = m_seek->targetUs](MprisService& mpris) {
    if (busName.empty()) {
      mpris.setPositionActive(targetUs);
    } else {
      mpris.setPosition(busName, targetUs);
    }
  });
}

bool MediaPlayer::needsFrameTick() const {
  return m_view.visualizer != nullptr
      && m_spectrumListenerId != 0
      && (!m_spectrum->idle() || !m_view.visualizer->converged() || m_visualizerShown);
}

bool MediaPlayer::onFrameTick(float deltaMs) {
  if (m_view.visualizer == nullptr || m_spectrumListenerId == 0) {
    return false;
  }
  const bool wasShown = m_visualizerShown;
  syncVisualizer();
  pullSpectrum();
  return m_view.visualizer->advance(deltaMs, !m_spectrum->idle()) || m_visualizerShown != wasShown;
}

void MediaPlayer::setBadApple(bool enabled) {
  if (enabled == m_badApple) {
    return;
  }
  m_badApple = enabled;
  m_view.progress->setThumbGlyph(enabled ? "apple-filled" : "");
  m_view.progress->setThumbSize((enabled ? kSeekBarHeight : kSliderThumbSize) * m_scale);
  // The transport buttons use OnSurface too. Keep them legible over both wave layers.
  const auto wave = enabled ? colorSpecFromRole(ColorRole::OnSurface, 0.6F) : colorSpecFromRole(ColorRole::Primary);
  m_view.visualizer->setGradient(wave, wave);
  m_host.requestLayout();
}

void MediaPlayer::pullSpectrum() {
  if (m_spectrumListenerId != 0 && (!m_spectrum->idle() || !m_view.visualizer->converged())) {
    m_view.visualizer->setValues(m_spectrum->values(m_spectrumListenerId));
  }
}

void MediaPlayer::setActive(bool active) {
  m_active = active;
  if (!active) {
    m_progressTimer.stop();
    m_displayed.trackSignature.clear();
    m_displayed.sampledAt = {};
    m_settleUntil = {};
  }
  syncVisualizer();
}

void MediaPlayer::setVisualizerEnabled(bool enabled) {
  m_visualizerEnabled = enabled;
  syncVisualizer();
}

void MediaPlayer::syncVisualizer() {
  if (m_spectrum != nullptr) {
    const bool listen = m_active && m_visualizerEnabled;
    if (listen && m_spectrumListenerId == 0) {
      // Going idle also needs a tick, to fade the wave out.
      m_spectrumListenerId =
          m_spectrum->addChangeListener(kAudioSpectrumWaveBands, [this] { m_host.requestFrameTick(); });
    } else if (!listen && m_spectrumListenerId != 0) {
      m_spectrum->removeChangeListener(std::exchange(m_spectrumListenerId, 0));
    }
  }
  const bool show = m_visualizerEnabled && m_spectrum != nullptr && !m_spectrum->idle();
  auto* wave = m_view.visualizer;
  if (wave == nullptr || show == m_visualizerShown) {
    return;
  }
  m_visualizerShown = show;
  const float alpha = m_presentation == Presentation::Panel ? kPanelVisualizerAlpha : kVisualizerAlpha;
  const float opacity = show ? alpha : 0.0F;
  if (show) {
    wave->setVisible(true);
  }
  auto* animations = wave->animationManager();
  if (animations == nullptr) {
    wave->setOpacity(opacity);
    wave->setVisible(show);
    return;
  }
  animations->cancelForOwner(wave);
  animations->animate(
      wave->opacity(), opacity, Style::animSlow, Easing::EaseOutCubic, [wave](float value) { wave->setOpacity(value); },
      [wave, show] { wave->setVisible(show); }, wave
  );
  m_host.requestFrameTick();
}
