#include "shell/control_center/tabs/audio/program_list.h"

#include "config/config_service.h"
#include "core/ui_phase.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "pipewire/pipewire_service.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tabs/audio/device_menu.h"
#include "shell/control_center/tabs/audio/program_identity.h"
#include "shell/control_center/tabs/audio/program_row.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <unordered_map>
#include <utility>

namespace {

  constexpr auto kVolumeCommitInterval = std::chrono::milliseconds(16);

  std::vector<MprisPlayerInfo> allMprisPlayers(const MprisService* mpris) {
    if (mpris == nullptr) {
      return {};
    }
    return mpris->listPlayers();
  }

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

ProgramVolumeList::ProgramVolumeList(
    PipeWireService* audio, const MprisService* mpris, const ConfigService& config, AudioDeviceMenu& menu
)
    : m_audio(audio), m_mpris(mpris), m_config(config), m_menu(menu) {}

std::unique_ptr<ScrollView> ProgramVolumeList::create(float scale) {
  m_scale = scale;
  auto scroll = ui::scrollView({
      .out = &m_scroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& view) {
        view.clearFill();
        view.clearBorder();
      },
  });

  m_list = scroll->content();
  m_list->setDirection(FlexDirection::Vertical);
  m_list->setAlign(FlexAlign::Stretch);
  m_list->setGap(Style::spaceSm * scale);
  return scroll;
}

bool ProgramVolumeList::dragging() const noexcept { return std::ranges::any_of(m_rows, &ProgramVolumeRow::dragging); }

void ProgramVolumeList::sync(Renderer& renderer) {
  rebuildRows(renderer);
  syncRows();
}

void ProgramVolumeList::onClose() {
  flushVolume();
  m_scroll = nullptr;
  m_list = nullptr;
  m_rows.clear();
  m_lastListKey.clear();
  m_lastSliderMax = -1.0F;
}

void ProgramVolumeList::openRoutingMenu(const Node& anchor, std::uint32_t streamId) {
  const AudioState& state = m_audio->state();
  const auto stream = std::ranges::find(state.programOutputs, streamId, &AudioNode::id);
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

  m_menu.open(anchor, m_scale, std::move(entries), [this, streamId](std::uint32_t id) {
    m_audio->moveProgramOutput(streamId, id);
  });
}

void ProgramVolumeList::rebuildRows(Renderer& renderer) {
  uiAssertNotRendering("ProgramVolumeList::rebuildRows");

  const float sliderMax = maxAudioVolume(m_config.config().audio);
  const float sliderMaxAbs = std::abs(sliderMax - m_lastSliderMax);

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

  if (nextKey == m_lastListKey && sliderMaxAbs < 0.0001F) {
    return;
  }

  while (!m_list->children().empty()) {
    m_list->removeChild(m_list->children().front().get());
  }
  m_rows.clear();

  if (!connected || m_audio->state().programOutputs.empty()) {
    m_list->addChild(
        ui::label(
            {.text = i18n::tr(
                 connected ? "control-center.audio.no-application-audio" : "control-center.audio.unavailable-title"
             ),
             .font = {.size = Style::fontSizeBody * m_scale},
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        )
    );
  } else {
    const auto& state = m_audio->state();
    const auto players = allMprisPlayers(m_mpris);
    for (const auto& sink : sortedDevices(state.programOutputs)) {
      const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, sink);
      auto row = std::make_unique<ProgramVolumeRow>(
          *m_audio, sink.id, sliderMax, m_scale,
          ProgramVolumeRow::Callbacks{
              .queueVolume = [this, streamId = sink.id](float value) { queueVolume(streamId, value); },
              .commitVolume = [this] { flushVolume(); },
              .openRoutingMenu =
                  [this, streamId = sink.id](const Node& anchor) {
                    if (!m_menu.dismiss()) {
                      openRoutingMenu(anchor, streamId);
                    }
                  },
          }
      );
      row->syncFromNode(sink, player, sliderMax, players.size());
      m_rows.push_back(row.get());
      m_list->addChild(std::move(row));
    }
  }

  m_list->layout(renderer);
  m_lastListKey = nextKey;
  m_lastSliderMax = sliderMax;
}

void ProgramVolumeList::syncRows() {
  if (m_audio == nullptr || m_rows.empty()) {
    return;
  }

  const AudioState& state = m_audio->state();
  const float sliderMax = maxAudioVolume(m_config.config().audio);
  const std::vector<MprisPlayerInfo> players = allMprisPlayers(m_mpris);

  std::unordered_map<std::uint32_t, const AudioNode*> outputsById;
  outputsById.reserve(state.programOutputs.size());
  for (const auto& s : state.programOutputs) {
    outputsById.emplace(s.id, &s);
  }

  const Config& config = m_config.config();
  const auto tint = effectiveShellAppIconColorizationTint(config.shell, config.audio.colorizeIcons);
  for (ProgramVolumeRow* row : m_rows) {
    row->setIconColorization(tint);
    const auto it = outputsById.find(row->id());
    if (it == outputsById.end()) {
      continue;
    }
    const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, *it->second);
    row->syncFromNode(*it->second, player, sliderMax, players.size());
  }
}

void ProgramVolumeList::queueVolume(std::uint32_t streamId, float value) {
  m_pendingVolume = PendingVolume{
      .streamId = streamId,
      .volume = std::clamp(value, 0.0F, maxAudioVolume(m_config.config().audio)),
  };
  m_volumeDebounceTimer.start(kVolumeCommitInterval, [this] { flushVolume(); });
}

void ProgramVolumeList::flushVolume() {
  if (m_pendingVolume) {
    m_audio->setProgramOutputVolume(
        m_pendingVolume->streamId, std::clamp(m_pendingVolume->volume, 0.0F, maxAudioVolume(m_config.config().audio))
    );
  }
  m_volumeDebounceTimer.stop();
  m_pendingVolume.reset();
}
