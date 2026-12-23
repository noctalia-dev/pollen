#include "shell/control_center/tabs/audio/audio_tab.h"

#include "config/config_service.h"
#include "core/ui_phase.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "icons/app_icon_state.h"
#include "icons/icon_resolver.h"
#include "pipewire/pipewire_service.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/program_identity.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/image.h"
#include "ui/palette.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  constexpr auto kVolumeCommitInterval = std::chrono::milliseconds(16);

  // Application icons for AudioTab rows. Must stay function-local: at TU scope
  // its icon-theme walk runs before main(), on every CLI invocation.
  IconResolver& audioTabIconResolver() {
    static IconResolver resolver;
    return resolver;
  }

  std::vector<MprisPlayerInfo> allMprisPlayers(const MprisService* mpris) {
    if (mpris == nullptr) {
      return {};
    }
    return mpris->listPlayers();
  }

  constexpr float kIdentityGrow = 0.85F;

  class ProgramVolumeRow : public Flex {
  public:
    void setIconColorization(std::optional<ColorSpec> tint) { m_icon->setAppIconColorization(tint); }

    ProgramVolumeRow(
        PipeWireService* audio, std::uint32_t id, float sliderMax, float scale,
        std::function<void(float)> onQueueVolume, std::function<void()> onCommitVolume
    )
        : m_audio(audio), m_id(id), m_onQueueVolume(std::move(onQueueVolume)),
          m_onCommitVolume(std::move(onCommitVolume)) {
      setDirection(FlexDirection::Horizontal);
      setAlign(FlexAlign::Center);
      setGap(Style::spaceMd * scale);
      setMinHeight(Style::controlHeightLg * scale);
      m_iconSize = Style::baseGlyphSize * 1.5F * scale;

      addChild(iconButton(
          scale, "volume",
          [this] {
            if (m_audio) {
              m_audio->setProgramOutputMuted(m_id, !m_muted);
              PanelManager::instance().refresh();
            }
          },
          &m_muteButton
      ));

      auto identity = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .flexGrow = kIdentityGrow});
      identity->addChild(
          ui::image({
              .out = &m_icon,
              .fit = ImageFit::Contain,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .width = m_iconSize,
              .height = m_iconSize,
              .visible = false,
              .configure = [this](Image& image) {
                image.setAsyncReadyCallback([this] {
                  if (m_icon->loadState() == ImageLoadState::Failed) {
                    m_icon->setVisible(false);
                    m_lastIconPath.clear();
                  }
                  PanelManager::instance().requestLayout();
                });
              },
          })
      );
      identity->addChild(levelLabels(scale, {.out = &m_appNameLabel}, {.out = &m_subtitleLabel, .visible = false}));
      auto route = iconButton(
          scale, "headphones",
          [this] {
            if (m_onRoutingMenuRequested) {
              m_onRoutingMenuRequested(m_routingButton);
            }
          },
          &m_routingButton
      );
      route->setTooltip(i18n::tr("control-center.audio.route"));
      identity->addChild(std::move(route));
      addChild(std::move(identity));

      addChild(levelSlider(
          scale, &m_slider, sliderMax,
          [this](double value) {
            if (m_syncing || !m_audio) {
              return;
            }
            m_valueLabel->setText(std::format("{:.0f}%", value * 100));
            m_onQueueVolume(static_cast<float>(value));
          },
          [this] { m_onCommitVolume(); }
      ));
      addChild(levelPercent(scale, &m_valueLabel));
    }

    void doLayout(Renderer& renderer) override {
      if (m_icon != nullptr) {
        const bool changed = m_iconState.update(AppIconSource::DESKTOP);
        if (changed || m_iconDirty) {
          m_iconDirty = false;
          const int targetPx = static_cast<int>(std::round(m_iconSize));
          const auto icon = audioTabIconResolver().resolveAppIcon(
              {
                  .appId = m_appId,
                  .desktopIcon = m_desktopIcon,
                  .fallbackNames = m_iconCandidates,
                  .fallbackIcon = {},
              },
              targetPx
          );
          if (!icon.empty() && (changed || icon.icon.path != m_lastIconPath)) {
            m_icon->setSourceAppIcon(renderer, icon, targetPx);
          }
          m_lastIconPath = icon.icon.path;
          m_icon->setVisible(!icon.empty() && m_icon->loadState() != ImageLoadState::Failed);
        }
      }

      Flex::doLayout(renderer);
    }

    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      return measureByLayout(renderer, constraints);
    }

    void doArrange(Renderer& renderer, const LayoutRect& rect) override { arrangeByLayout(renderer, rect); }

    void setRoutingMenuRequestedCallback(std::function<void(Node*)> callback) {
      m_onRoutingMenuRequested = std::move(callback);
    }

    void
    syncFromNode(const AudioNode& node, const MprisPlayerInfo* player, float sliderMax, std::size_t mprisPlayerCount) {
      const bool isSink = node.mediaClass == "Audio/Sink";
      const program_identity::ProgramIdentity resolved = isSink
          ? program_identity::ProgramIdentity{.displayName = audioDeviceLabel(node)}
          : program_identity::resolve(node, player);
      const std::string& resolvedAppName = resolved.displayName;
      program_identity::logDesktopEntryMatchIfChanged(m_desktopMatchLogKey, node.id, resolved.desktop);
      program_identity::logResolutionIfChanged(
          m_programResolutionLogKey, node, player, resolvedAppName, mprisPlayerCount
      );

      const std::string title = program_identity::mediaTitle(node, player, resolvedAppName);
      m_appNameLabel->setText(resolvedAppName);
      const bool showSubtitle = !isSink && !title.empty() && title != resolvedAppName;
      if (m_subtitleLabel->visible() != showSubtitle) {
        m_subtitleLabel->setVisible(showSubtitle);
      }
      if (showSubtitle) {
        if (m_subtitleLabel->text() != title) {
          m_subtitleLabel->setText(title);
        }
      } else if (!m_subtitleLabel->text().empty()) {
        m_subtitleLabel->setText("");
      }

      const float displayedVolume = std::max(0.0F, node.volume);
      m_muted = node.muted;
      m_muteButton->setGlyph(m_muted ? "volume-off" : "volume");
      m_slider->setOpacity(m_muted ? 0.45F : 1.0F);
      m_routingButton->setVisible(!isSink);
      m_routingButton->setSelected(node.routePinned);
      if (!m_slider->dragging()) {
        m_syncing = true;
        m_slider->setRange(0.0F, sliderMax);
        m_slider->setValue(std::min(displayedVolume, sliderMax));
        m_syncing = false;
        m_valueLabel->setText(std::format("{:.0f}%", displayedVolume * 100));
      }

      auto names = program_identity::iconNames(node, resolvedAppName);
      const auto& id = resolved.desktop ? resolved.desktop->id : node.applicationId;
      const std::string_view desktopIcon =
          resolved.desktop ? std::string_view(resolved.desktop->icon) : std::string_view{};
      if (m_appId != id || m_desktopIcon != desktopIcon || m_iconCandidates != names) {
        m_appId = id;
        m_desktopIcon = desktopIcon;
        m_iconCandidates = std::move(names);
        m_iconDirty = true;
      }
    }

    std::uint32_t id() const noexcept { return m_id; }
    bool dragging() const noexcept { return m_slider != nullptr && m_slider->dragging(); }

  private:
    PipeWireService* m_audio = nullptr;
    std::uint32_t m_id = 0;

    Image* m_icon = nullptr;
    float m_iconSize = 0.0F;
    Label* m_appNameLabel = nullptr;
    Label* m_subtitleLabel = nullptr;

    AppIconState m_iconState;
    bool m_iconDirty = true;
    std::string m_appId;
    std::string m_desktopIcon;
    std::string m_lastIconPath;
    std::vector<std::string> m_iconCandidates;
    std::string m_programResolutionLogKey;
    std::string m_desktopMatchLogKey;

    Slider* m_slider = nullptr;
    Label* m_valueLabel = nullptr;
    Button* m_muteButton = nullptr;
    Button* m_routingButton = nullptr;

    bool m_syncing = false;
    bool m_muted = false;

    std::function<void(float)> m_onQueueVolume;
    std::function<void()> m_onCommitVolume;
    std::function<void(Node*)> m_onRoutingMenuRequested;
  };

  std::vector<AudioNode> sortedDevices(const std::vector<AudioNode>& devices) {
    std::vector<AudioNode> sorted = devices;
    std::ranges::sort(sorted, [](const AudioNode& a, const AudioNode& b) {
      const std::string& left = !a.description.empty() ? a.description : a.name;
      const std::string& right = !b.description.empty() ? b.description : b.name;
      if (left != right) {
        return left < right;
      }
      return a.id < b.id;
    });
    return sorted;
  }

} // namespace

AudioTab::AudioTab(
    PipeWireService* audio, EasyEffectsService* easyEffects, MprisService* mpris, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_audio(audio), m_easyEffects(easyEffects), m_mpris(mpris), m_config(config),
      m_deviceMenu(*wayland, *renderContext),
      m_output(AudioEffectsProfileKind::Output, audio, easyEffects, *config, m_deviceMenu),
      m_input(AudioEffectsProfileKind::Input, audio, easyEffects, *config, m_deviceMenu) {
  m_appIconColorizeConn =
      shellAppIconColorizationChanged().connect([] { PanelManager::instance().requestUpdateOnly(); });
}

AudioTab::~AudioTab() = default;

void AudioTab::openProgramRoutingMenu(Node* anchor, std::uint32_t programStreamId) {
  if (m_audio == nullptr || anchor == nullptr) {
    return;
  }

  const AudioState& state = m_audio->state();
  const auto stream = std::ranges::find(state.programOutputs, programStreamId, &AudioNode::id);
  if (stream == state.programOutputs.end()) {
    return;
  }

  // Entry id 0 clears the route: the stream follows the default sink again.
  std::vector<ContextMenuControlEntry> entries{
      ContextMenuControlEntry{
          .id = 0,
          .label = i18n::tr("control-center.audio.default-device"),
          .checkmark = true,
          .toggleState = stream->routePinned ? 0 : 1,
      },
      ContextMenuControlEntry{.separator = true},
  };
  std::ranges::move(
      audioDeviceEntries(
          state.sinks, state.defaultSinkId, stream->routePinned ? std::optional(stream->routeSinkId) : std::nullopt
      ),
      std::back_inserter(entries)
  );

  m_deviceMenu.open(*anchor, contentScale(), std::move(entries), [this, programStreamId](std::uint32_t id) {
    m_audio->moveProgramOutput(programStreamId, id);
  });
}

bool AudioTab::dragging() const noexcept {
  if (m_output.dragging() || m_input.dragging()) {
    return true;
  }
  return std::ranges::any_of(m_programRows, [](Flex* row) { return static_cast<ProgramVolumeRow*>(row)->dragging(); });
}

bool AudioTab::dismissTransientUi() { return m_deviceMenu.dismiss(); }

std::unique_ptr<Flex> AudioTab::create() {
  const float scale = contentScale();

  auto devices = ui::row(
      {.align = FlexAlign::Stretch, .gap = Style::spaceLg * scale}, m_output.create(scale, panelCardOpacity()),
      ui::separator({}), m_input.create(scale, panelCardOpacity())
  );
  auto tab = ui::column(
      {.out = &m_rootLayout, .align = FlexAlign::Stretch, .gap = Style::spaceMd * scale}, std::move(devices),
      ui::separator({})
  );
  tab->addChild(
      ui::label(
          {.text = i18n::tr("control-center.audio.application-volumes"),
           .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold}}
      )
  );

  auto programScroll = ui::scrollView({
      .out = &m_programScroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& scroll) {
        scroll.clearFill();
        scroll.clearBorder();
      },
  });

  m_programList = programScroll->content();
  m_programList->setDirection(FlexDirection::Vertical);
  m_programList->setAlign(FlexAlign::Stretch);
  m_programList->setGap(Style::spaceSm * scale);

  tab->addChild(std::move(programScroll));

  if (m_easyEffects != nullptr) {
    m_easyEffects->refreshProfiles();
    m_easyEffects->refreshActiveEffectsProfiles();
  }

  return tab;
}

void AudioTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }

  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
}

void AudioTab::doUpdate(Renderer& renderer) {
  if (!m_rootLayout) {
    return;
  }
  rebuildProgramVolumes(renderer);
  syncProgramVolumeRows();
  m_output.sync();
  m_input.sync();
}

void AudioTab::onClose() {
  m_output.onClose();
  m_input.onClose();
  flushPendingProgramVolumes();
  m_programSinkDebounceTimer.stop();
  m_rootLayout = nullptr;
  m_programScroll = nullptr;
  m_programList = nullptr;
  m_programRows.clear();
  m_lastProgramListKey.clear();
  m_lastProgramSliderMax = -1.0F;
  m_deviceMenu.close();
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
}

void AudioTab::rebuildProgramVolumes(Renderer& renderer) {
  uiAssertNotRendering("AudioTab::rebuildProgramVolumes");
  if (m_programList == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float sliderMax = sliderMaximum();
  const float sliderMaxAbs = std::abs(sliderMax - m_lastProgramSliderMax);

  auto identityKey = [](const std::vector<AudioNode>& devices) -> std::string {
    std::string key;
    const auto sorted = sortedDevices(devices);
    key.reserve(sorted.size() * 48);
    for (const auto& node : sorted) {
      key += std::to_string(node.id);
      key.push_back(':');
      key += node.applicationId;
      key.push_back(':');
      key += node.applicationBinary;
      key.push_back(':');
      key += node.applicationName;
      key.push_back('\n');
    }
    return key;
  };

  const bool connected = m_audio && m_audio->coreHandle();
  const std::string nextKey = connected ? identityKey(m_audio->state().programOutputs) : "unavailable_program_outputs";

  if (nextKey == m_lastProgramListKey && sliderMaxAbs < 0.0001F) {
    return;
  }

  while (!m_programList->children().empty()) {
    m_programList->removeChild(m_programList->children().front().get());
  }
  m_programRows.clear();

  if (!connected || m_audio->state().programOutputs.empty()) {
    m_programList->addChild(
        ui::label(
            {.text = i18n::tr(
                 connected ? "control-center.audio.no-application-audio" : "control-center.audio.unavailable-title"
             ),
             .font = {.size = Style::fontSizeBody * scale},
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        )
    );
  } else {
    const auto& state = m_audio->state();
    const auto players = allMprisPlayers(m_mpris);
    for (const auto& sink : sortedDevices(state.programOutputs)) {
      const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, sink);
      auto row = std::make_unique<ProgramVolumeRow>(
          m_audio, sink.id, sliderMax, scale,
          [this, sinkId = sink.id](float value) { queueProgramSinkVolume(sinkId, value); },
          [this] { flushPendingProgramVolumes(); }
      );
      row->syncFromNode(sink, player, sliderMax, players.size());
      row->setRoutingMenuRequestedCallback([this, streamId = sink.id](Node* anchor) {
        if (!dismissTransientUi()) {
          openProgramRoutingMenu(anchor, streamId);
        }
      });
      m_programRows.push_back(row.get());
      m_programList->addChild(std::move(row));
    }
  }

  m_programList->layout(renderer);
  m_lastProgramListKey = nextKey;
  m_lastProgramSliderMax = sliderMax;
}

void AudioTab::syncProgramVolumeRows() {
  if (m_audio == nullptr || m_programRows.empty()) {
    return;
  }

  const AudioState& state = m_audio->state();
  const float sliderMax = sliderMaximum();
  const std::vector<MprisPlayerInfo> players = allMprisPlayers(m_mpris);

  std::unordered_map<std::uint32_t, const AudioNode*> outputsById;
  outputsById.reserve(state.programOutputs.size());
  for (const auto& s : state.programOutputs) {
    outputsById.emplace(s.id, &s);
  }

  const auto tint = m_config != nullptr
      ? effectiveShellAppIconColorizationTint(m_config->config().shell, m_config->config().audio.colorizeIcons)
      : std::nullopt;
  for (Flex* node : m_programRows) {
    auto* row = static_cast<ProgramVolumeRow*>(node);
    row->setIconColorization(tint);
    const auto it = outputsById.find(row->id());
    if (it == outputsById.end()) {
      continue;
    }
    const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, *it->second);
    row->syncFromNode(*it->second, player, sliderMax, players.size());
  }
}

void AudioTab::queueProgramSinkVolume(std::uint32_t id, float value) {
  if (m_audio == nullptr || id == 0) {
    return;
  }

  const float sliderMax = sliderMaximum();
  m_pendingProgramSinkId = id;
  m_pendingProgramSinkVolume = std::clamp(value, 0.0F, sliderMax);

  m_programSinkDebounceTimer.stop();
  m_programSinkDebounceTimer.start(kVolumeCommitInterval, [this] { flushPendingProgramVolumes(); });
}

void AudioTab::flushPendingProgramVolumes() {
  if (m_audio == nullptr) {
    m_programSinkDebounceTimer.stop();
    m_pendingProgramSinkId = 0;
    m_pendingProgramSinkVolume = -1.0F;
    return;
  }

  const float sliderMax = sliderMaximum();

  if (m_pendingProgramSinkVolume >= 0.0F && m_pendingProgramSinkId != 0) {
    const auto sinkId = m_pendingProgramSinkId;
    const float volume = std::clamp(m_pendingProgramSinkVolume, 0.0F, sliderMax);
    m_audio->setProgramOutputVolume(sinkId, volume);
  }
  m_programSinkDebounceTimer.stop();
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
}

float AudioTab::sliderMaximum() const { return m_config ? maxAudioVolume(m_config->config().audio) : 1.0F; }
