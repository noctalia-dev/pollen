#include "shell/control_center/tabs/audio/device_card.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "pipewire/pipewire_service.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/device_menu.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/palette.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

using namespace control_center;

namespace {

  constexpr auto kVolumeCommitInterval = std::chrono::milliseconds(16);

} // namespace

AudioDeviceCard::AudioDeviceCard(
    AudioEffectsProfileKind kind, PipeWireService* audio, EasyEffectsService* easyEffects, const ConfigService& config,
    AudioDeviceMenu& menu
)
    : m_kind(kind), m_audio(audio), m_easyEffects(easyEffects), m_config(config), m_menu(menu) {}

const AudioNode* AudioDeviceCard::defaultDevice() const {
  if (m_audio == nullptr) {
    return nullptr;
  }
  return isInput() ? m_audio->defaultSource() : m_audio->defaultSink();
}

const std::vector<AudioNode>& AudioDeviceCard::devices() const {
  const AudioState& state = m_audio->state();
  return isInput() ? state.sources : state.sinks;
}

bool AudioDeviceCard::dragging() const noexcept {
  return m_controls.slider != nullptr && m_controls.slider->dragging();
}

std::unique_ptr<Flex> AudioDeviceCard::create(float scale, float surfaceOpacity) {
  auto device = ui::button({
      .out = &m_controls.menuButton,
      .enabled = false,
      .contentAlign = ButtonContentAlign::Start,
      .variant = ButtonVariant::Ghost,
      .padding = 0,
      .gap = Style::spaceSm * scale,
      .onClick = [this, scale] {
        if (!m_menu.dismiss()) {
          openMenu(scale);
        }
      },
  });
  device->setMinHeight(Style::controlHeightLg * scale);
  device->setHoverSuppressed(true);
  device->addChild(levelLabels(
      scale,
      {.text = i18n::tr(
           isInput() ? "control-center.audio.input-device-prefix" : "control-center.audio.output-device-prefix"
       )},
      {.out = &m_controls.deviceLabel, .ellipsize = TextEllipsize::Middle}
  ));
  device->addChild(
      ui::glyph(
          {.glyph = "chevron-down",
           .glyphSize = Style::baseGlyphSize * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      )
  );

  auto slider = levelSlider(
      scale, &m_controls.slider, maxAudioVolume(m_config.config().audio),
      [this](double value) {
        if (m_syncing || m_audio == nullptr) {
          return;
        }
        m_volumeDebounceTimer.stop();
        queueVolume(static_cast<float>(value));
        flushVolume();
        m_controls.valueLabel->setText(std::format("{:.0f}%", value * 100));
      },
      [this] {
        m_volumeDebounceTimer.stop();
        flushVolume();
      }
  );

  return ui::column(
      {.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .flexGrow = 1.0F}, std::move(device),
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
          iconButton(
              scale, isInput() ? "microphone" : "volume", [this] { toggleMute(); }, &m_controls.muteButton
          ),
          std::move(slider), levelPercent(scale, &m_controls.valueLabel)
      ),
      ui::row(
          {
              .out = &m_controls.effectsProfileRow,
              .align = FlexAlign::Center,
              .gap = Style::spaceSm * scale,
              .visible = false,
              .participatesInLayout = false,
          },
          ui::label({
              .text = i18n::tr("control-center.audio.effects-profile") + ":",
              .font = {.size = Style::fontSizeCaption * scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          ui::select({
              .out = &m_controls.effectsProfileSelect,
              .placeholder = i18n::tr("control-center.audio.choose-effects-profile"),
              .fontSize = Style::fontSizeCaption * scale,
              .controlHeight = Style::controlHeightSm * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .glyphSize = Style::fontSizeBody * scale,
              .notifyOnReselect = true,
              .enabled = false,
              .surfaceOpacity = surfaceOpacity,
              .height = Style::controlHeightSm * scale,
              .flexGrow = 1.0F,
          })
      )
  );
}

void AudioDeviceCard::openMenu(float scale) {
  const AudioState& state = m_audio->state();
  const std::uint32_t defaultId = isInput() ? state.defaultSourceId : state.defaultSinkId;
  m_menu.open(
      *m_controls.menuButton, scale, audioDeviceEntries(devices(), defaultId, defaultId), [this](std::uint32_t id) {
        if (isInput()) {
          m_audio->setDefaultSource(id);
        } else {
          m_audio->setDefaultSink(id);
        }
      }
  );
}

void AudioDeviceCard::toggleMute() {
  const AudioNode* device = defaultDevice();
  if (device == nullptr) {
    return;
  }

  if (isInput()) {
    m_audio->setSourceMuted(device->id, !device->muted);
  } else {
    m_audio->setSinkMuted(device->id, !device->muted);
  }
  PanelManager::instance().refresh();
}

void AudioDeviceCard::sync() {
  syncEffectsProfiles();
  syncDevice();
}

void AudioDeviceCard::syncDevice() {
  const float maximum = maxAudioVolume(m_config.config().audio);
  const AudioNode* device = defaultDevice();
  const bool canChoose = m_audio != nullptr && !devices().empty();
  const bool input = isInput();

  const std::string name = device ? audioDeviceLabel(*device) : "";
  m_controls.menuButton->setEnabled(canChoose);
  m_controls.menuButton->setTooltip(name);
  if (device) {
    m_controls.deviceLabel->setText(name);
  } else if (canChoose) {
    m_controls.deviceLabel->setText(
        i18n::tr(input ? "control-center.audio.no-input-selected" : "control-center.audio.no-output-selected")
    );
  } else {
    m_controls.deviceLabel->setText(
        i18n::tr(input ? "control-center.audio.no-input-devices" : "control-center.audio.no-output-devices")
    );
  }
  const bool available = device && device->available;
  const bool muted = available && device->muted;
  m_controls.muteButton->setEnabled(available);
  m_controls.muteButton->setGlyph(
      input ? (muted ? "microphone-off" : "microphone") : (muted ? "volume-off" : "volume")
  );
  m_controls.slider->setEnabled(available);
  m_controls.slider->setOpacity(muted ? 0.45F : 1.0F);
  if (m_controls.slider->dragging()) {
    return;
  }

  float volume = available ? std::max(0.0F, device->volume) : 0.0F;
  if (available && m_pendingVolume && m_pendingVolume->deviceId == device->id) {
    volume = m_pendingVolume->volume;
  }
  if (!m_pendingVolume) {
    // Something else may have changed the volume since; a step back to the value last sent from here still counts.
    m_lastSentVolume = volume;
  }
  // The label also reports levels above the configured slider range.
  m_syncing = true;
  m_controls.slider->setRange(0.0F, maximum);
  m_controls.slider->setValue(std::min(volume, maximum));
  m_syncing = false;
  m_controls.valueLabel->setText(available ? std::format("{:.0f}%", volume * 100) : "—");
}

void AudioDeviceCard::syncEffectsProfiles() {
  const auto profiles = m_easyEffects != nullptr ? m_easyEffects->effectsProfiles(m_kind) : std::vector<std::string>{};
  const std::string active = m_easyEffects != nullptr ? m_easyEffects->activeEffectsProfile(m_kind) : std::string{};

  std::string key = active;
  key.push_back('\n');
  for (const auto& profile : profiles) {
    key += profile;
    key.push_back('\n');
  }
  if (key == m_lastEffectsProfileListKey) {
    return;
  }
  m_lastEffectsProfileListKey = std::move(key);

  Select* select = m_controls.effectsProfileSelect;
  const bool hasProfiles = !profiles.empty();
  m_controls.effectsProfileRow->setVisible(hasProfiles);
  m_controls.effectsProfileRow->setParticipatesInLayout(hasProfiles);
  select->setEnabled(hasProfiles);
  select->setOnSelectionChanged(nullptr);
  select->setOptions(profiles);
  if (!hasProfiles) {
    select->clearSelection();
    return;
  }

  const auto selected = std::ranges::find(profiles, active);
  if (selected != profiles.end()) {
    select->setSelectedIndex(static_cast<std::size_t>(std::distance(profiles.begin(), selected)));
  } else {
    select->clearSelection();
  }

  select->setOnSelectionChanged([this](std::size_t /*index*/, std::string_view profile) {
    if (profile.empty()) {
      return;
    }
    if (!m_easyEffects->loadEffectsProfile(m_kind, profile)) {
      m_lastEffectsProfileListKey.clear();
    }
    PanelManager::instance().refresh();
  });
}

void AudioDeviceCard::queueVolume(float value) {
  const AudioNode* device = defaultDevice();
  m_pendingVolume = PendingVolume{
      .deviceId = device != nullptr ? device->id : 0,
      .volume = std::clamp(value, 0.0F, maxAudioVolume(m_config.config().audio)),
  };
}

void AudioDeviceCard::flushVolume(bool force) {
  if (!m_pendingVolume) {
    return;
  }

  m_pendingVolume->volume = std::clamp(m_pendingVolume->volume, 0.0F, maxAudioVolume(m_config.config().audio));
  const auto [deviceId, volume] = *m_pendingVolume;
  const bool sliderDragging = dragging();

  bool shouldSend = deviceId != 0 && (force || std::abs(volume - m_lastSentVolume) >= 0.0001F);
  if (shouldSend && !force && sliderDragging) {
    const auto now = std::chrono::steady_clock::now();
    const auto nextSendAt = m_lastCommitAt + kVolumeCommitInterval;
    if (now < nextSendAt) {
      m_volumeDebounceTimer.start(std::chrono::duration_cast<std::chrono::milliseconds>(nextSendAt - now), [this] {
        flushVolume();
      });
      shouldSend = false;
    }
  }
  if (shouldSend) {
    if (isInput()) {
      m_audio->setSourceVolume(deviceId, volume);
    } else {
      m_audio->setSinkVolume(deviceId, volume);
    }
    m_audio->emitVolumePreview(isInput(), deviceId, volume);
    m_lastSentVolume = volume;
    m_lastCommitAt = std::chrono::steady_clock::now();
  }
  if (force || !sliderDragging) {
    m_pendingVolume.reset();
    m_volumeDebounceTimer.stop();
  }
}

void AudioDeviceCard::onClose() {
  flushVolume(true);
  m_volumeDebounceTimer.stop();
  m_controls = {};
  m_lastEffectsProfileListKey.clear();
  m_lastSentVolume = -1.0F;
  m_lastCommitAt = {};
}
