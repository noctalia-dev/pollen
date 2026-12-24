#include "shell/desktop/widgets/desktop_media_player_widget.h"

#include "core/ui_phase.h"
#include "dbus/mpris/mpris_service.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>

namespace {

  // A box narrower than this ratio puts the artwork above the track.
  constexpr float kBoxedHorizontalBreakpoint = 1.15F;
  constexpr int kMaxBackdropBlur = 96;

  int backdropDecodeSize(float size) {
    constexpr int kStep = 64;
    return std::clamp(static_cast<int>(std::ceil(size / kStep)) * kStep, 384, 768);
  }

} // namespace

DesktopMediaPlayerWidget::DesktopMediaPlayerWidget(
    MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, Options options
)
    : m_mpris(mpris), m_player(
                          mpris, httpClient, spectrum,
                          {
                              .refresh =
                                  [this] {
                                    requestUpdate();
                                    requestLayout();
                                  },
                              .advance = [this] { requestUpdate(); },
                              .requestLayout =
                                  [this] {
                                    if (!isLayingOut()) {
                                      requestLayout();
                                    }
                                  },
                              .requestFrameTick = [this] { requestFrameTick(); },
                          }
                      ),
      m_options(options) {
  m_options.albumArtBlur = std::clamp(m_options.albumArtBlur, 0, kMaxBackdropBlur);
}

void DesktopMediaPlayerWidget::create() {
  m_player.setVisualizerEnabled(m_options.audioVisualizer);
  auto player = m_player.create(contentScale());
  player->setZIndex(1);
  setRoot(std::move(player));
  m_player.setTextColor(m_options.color);
  m_player.setTextShadow(m_options.shadow);
  m_player.setActive(true);

  presentationRoot()->addChild(
      ui::image({
          .out = &m_backdrop,
          .fit = ImageFit::Cover,
          .visible = false,
          .participatesInLayout = false,
          .configure = [this](Image& image) {
            image.setHitTestVisible(false);
            // layoutBackdrop() shows the image once it has a texture.
            image.setAsyncReadyCallback([this] { requestLayout(); });
          },
      })
  );
  syncVisibility();
}

void DesktopMediaPlayerWidget::layout(Renderer& renderer) {
  UiPhaseScope layoutPhase(UiPhase::Layout);
  m_inLayout = true;
  struct InLayoutReset {
    bool& flag;
    ~InLayoutReset() { flag = false; }
  } inLayoutReset{m_inLayout};

  applyFont();
  doLayout(renderer);
  applyBackground();
  layoutBackdrop(renderer);

  // The wave spans the card, inside its rounded corners.
  const auto* card = presentationRoot();
  const float radius = backgroundRadius();
  m_player.placeVisualizer(radius - root()->x(), card->height() - root()->y(), card->width() - 2 * radius);
}

void DesktopMediaPlayerWidget::doLayout(Renderer& renderer) {
  // The box decides both the orientation and the scale, so the player fills it.
  const float boxWidth = boxInnerWidth();
  const float boxHeight = boxInnerHeight();
  const bool boxed = boxWidth > 0.0F && boxHeight > 0.0F;
  const bool vertical = boxed ? boxWidth / boxHeight < kBoxedHorizontalBreakpoint : m_options.vertical;
  const auto natural = MediaPlayer::naturalSize(vertical);
  m_contentScale = boxed ? std::min(boxWidth / natural.width, boxHeight / natural.height) : m_baseScale;

  m_player.setVertical(vertical);
  m_player.setScale(m_contentScale);
  update(renderer);
  m_player.layout(
      renderer, boxed ? boxWidth : natural.width * m_contentScale, boxed ? boxHeight : natural.height * m_contentScale
  );
}

void DesktopMediaPlayerWidget::layoutBackdrop(Renderer& renderer) {
  const auto& path = m_player.artworkPath();
  if (!m_options.albumArtBackground || path.empty()) {
    m_backdrop->clear(renderer);
    m_backdrop->setVisible(false);
    return;
  }

  const auto* card = presentationRoot();
  m_backdrop->setSize(card->width(), card->height());
  if (hasBackground()) {
    m_backdrop->setRadius(backgroundRadius());
  } else {
    m_backdrop->setStyleRadius(Style::radiusMd, contentScale());
  }
  const Color surface = withAlpha(colorForRole(ColorRole::Surface), 0.62F);
  m_backdrop->setScrim(
      ImageScrim{
          .direction = GradientDirection::Horizontal,
          .stops = {{{0.0F, surface}, {0.33F, surface}, {0.67F, surface}, {1.0F, surface}}},
          .enabled = true,
      }
  );
  m_backdrop->setSourceFile(
      renderer, path,
      {.targetSize = backdropDecodeSize(std::max(card->width(), card->height())),
       .mipmap = true,
       .blurRadius = static_cast<float>(m_options.albumArtBlur)}
  );
  m_backdrop->setVisible(m_backdrop->hasImage());
}

void DesktopMediaPlayerWidget::doUpdate(Renderer& renderer) {
  syncVisibility();
  m_player.update(renderer);
  if (!isLayingOut()) {
    // A new track changes text and artwork sizes; playback alone only repaints.
    if (root()->layoutDirty()) {
      requestLayout();
    } else {
      requestRedraw();
    }
  }
}

void DesktopMediaPlayerWidget::onFrameTick(float deltaMs, Renderer& /*renderer*/) {
  if (m_player.onFrameTick(deltaMs)) {
    requestRedraw();
  }
}

bool DesktopMediaPlayerWidget::applySetting(
    const std::string& key, const WidgetSettingValue& value,
    const std::unordered_map<std::string, WidgetSettingValue>& allSettings, Renderer& renderer
) {
  if (key == "color") {
    if (const auto* color = std::get_if<std::string>(&value)) {
      m_options.color = colorSpecFromConfigString(*color, key);
      m_player.setTextColor(m_options.color);
      return true;
    }
    return false;
  }
  if (key == "album_art_blur") {
    if (const auto* blur = std::get_if<std::int64_t>(&value)) {
      m_options.albumArtBlur = std::clamp(static_cast<int>(*blur), 0, kMaxBackdropBlur);
      requestLayout();
      return true;
    }
    return false;
  }

  bool* option = key == "shadow"      ? &m_options.shadow
      : key == "hide_when_no_media"   ? &m_options.hideWhenNoMedia
      : key == "album_art_background" ? &m_options.albumArtBackground
      : key == "audio_visualizer"     ? &m_options.audioVisualizer
                                      : nullptr;
  if (option == nullptr) {
    return DesktopWidget::applySetting(key, value, allSettings, renderer);
  }
  const auto* enabled = std::get_if<bool>(&value);
  if (enabled == nullptr) {
    return false;
  }
  *option = *enabled;
  m_player.setTextShadow(m_options.shadow);
  m_player.setVisualizerEnabled(m_options.audioVisualizer);
  syncVisibility();
  requestFrameTick();
  requestLayout();
  return true;
}

void DesktopMediaPlayerWidget::setEditorPreview(bool enabled) noexcept {
  m_editorPreview = enabled;
  if (root() != nullptr) {
    syncVisibility();
    requestLayout();
  }
}

void DesktopMediaPlayerWidget::syncVisibility() {
  const bool hasMedia = m_mpris != nullptr && m_mpris->activePlayer().has_value();
  presentationRoot()->setVisible(m_editorPreview || !m_options.hideWhenNoMedia || hasMedia);
}
