#include "features/sound/sound_page.h"

#include "app/toast.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace pollen {
  using namespace parts;
  using namespace std::chrono_literals;
  namespace {
    namespace wire = desktop::ipc::audio;
    using Clock = std::chrono::steady_clock;

    std::optional<wire::Status> snapshot() {
      auto state = desktop::ipc::audioStatus(desktop::ipc::socketPath(), Clock::now() + 750ms);
      if (!state) {
        return std::nullopt;
      }
      return std::move(*state);
    }

    std::string muteHint(bool input, bool muted) {
      if (input) {
        return i18n::tr(muted ? "settings.sound.unmute-input" : "settings.sound.mute-input");
      }
      return i18n::tr(muted ? "settings.sound.unmute-output" : "settings.sound.mute-output");
    }
  } // namespace

  SoundPage::SoundPage(PageHost page) : m_page(std::move(page)) {}

  void SoundPage::refresh() {
    auto state = snapshot();
    if (state != m_status) {
      m_status = std::move(state);
      m_refreshed = true;
      m_page.requestBody(true);
    }
  }

  void SoundPage::send(const Request& request) {
    auto reply = desktop::ipc::audioAction(desktop::ipc::socketPath(), request, Clock::now() + 150ms);
    if (!reply || !reply->get<bool>()) {
      m_page.toast.show(i18n::tr("settings.sound.error"), Notice::Error);
    } else if (const auto* volume = std::get_if<wire::Volume>(&request.change); volume && m_status) {
      auto& endpoint = request.input ? m_status->input : m_status->output;
      endpoint.volume = volume->percent;
      return;
    }
    m_page.requestBody(true);
  }

  void SoundPage::flushVolume() {
    m_volumeTimer.stop();
    if (auto request = std::exchange(m_pendingVolume, std::nullopt)) {
      send(*request);
    }
  }

  void SoundPage::addControls(Flex& content) {
    if (!std::exchange(m_refreshed, false)) {
      m_status = snapshot();
    }
    if (!m_status) {
      content.addChild(infoBox(i18n::tr("settings.sound.unavailable")));
      return;
    }
    addEndpoint(content, false, m_status->output);
    addEndpoint(content, true, m_status->input);
  }

  void SoundPage::addEndpoint(Flex& content, bool input, const Endpoint& endpoint) {
    auto& group = optionGroup(content, i18n::tr(input ? "settings.sound.input" : "settings.sound.output"));
    const auto& devices = endpoint.devices;
    if (devices.empty()) {
      group.addChild(infoBox(i18n::tr(input ? "settings.sound.no-input" : "settings.sound.no-output")));
      return;
    }

    const float width = std::min(400.F, m_page.layout.width * 0.6F);
    const auto active = std::ranges::find(devices, endpoint.defaultId, &Device::id);
    StringList labels;
    for (const auto& device : devices) {
      const bool duplicate = std::ranges::count(devices, device.label, &Device::label) > 1;
      labels.push_back(duplicate ? device.label + " · " + device.name : device.label);
    }
    auto line = fieldRow(i18n::tr(input ? "settings.sound.input-device" : "settings.sound.output-device"));
    line->addChild(
        ui::select({
            .options = std::move(labels),
            .selectedIndex = active == devices.end() ? 0U : static_cast<std::size_t>(active - devices.begin()),
            .clearSelection = active == devices.end(),
            .placeholder = i18n::tr("settings.sound.choose"),
            .width = width,
            .height = Style::controlHeight,
            .onSelectionChanged = [this, input, devices](std::size_t index, std::string_view) {
              const auto& device = devices.at(index);
              send({input, device.id, device.name, wire::Select{}});
            },
        })
    );
    group.addChild(std::move(line));
    if (active != devices.end()) {
      addVolume(group, input, endpoint, *active);
    }
    if (!endpoint.presets.empty()) {
      addPresets(group, input, endpoint, width);
    }
  }

  void SoundPage::addVolume(Flex& group, bool input, const Endpoint& endpoint, const Device& device) {
    auto line = row(Style::spaceMd);
    line->setPadding(0, Style::spaceMd, endpoint.presets.empty() ? Style::spaceMd : 0.F, Style::spaceMd);
    const bool muted = endpoint.muted;
    const auto* glyph = input ? (muted ? "microphone-off" : "microphone") : (muted ? "volume-off" : "volume");
    auto mute =
        button("", glyph, [this, input, device, muted] { send({input, device.id, device.name, wire::Mute{!muted}}); });
    mute->inputArea()->setTabFocusKey(input ? "sound.mute-input" : "sound.mute-output");
    mute->setTooltip(muteHint(input, muted));
    mute->setSelected(muted);
    mute->setEnabled(device.available);
    line->addChild(std::move(mute));

    auto label = text(device.available ? std::format("{}%", endpoint.volume) : "—");
    label->setMinWidth(Style::fontSizeBody * 3);
    label->setTextAlign(TextAlign::End);
    line->addChild(
        ui::slider({
            .minValue = 0,
            .maxValue = m_status->maxVolume,
            .step = 1,
            .value = endpoint.volume,
            .enabled = device.available,
            .wheelAdjustEnabled = false,
            .height = Style::controlHeight,
            .flexGrow = 1.F,
            .opacity = muted ? 0.45F : 1.F,
            .onValueChanged =
                [this, input, device, valueLabel = label.get()](double value) {
                  const auto percent = static_cast<int>(std::lround(value));
                  valueLabel->setText(std::format("{}%", percent));
                  m_pendingVolume = Request{input, device.id, device.name, wire::Volume{percent}};
                  if (!m_volumeTimer.active()) {
                    m_volumeTimer.start(16ms, [this] { flushVolume(); });
                  }
                },
            .onDragEnd = [this] { flushVolume(); },
        })
    );
    line->addChild(std::move(label));
    group.addChild(std::move(line));
  }

  void SoundPage::addPresets(Flex& group, bool input, const Endpoint& endpoint, float width) {
    const auto& presets = endpoint.presets;
    const auto selected = std::ranges::find(presets, endpoint.activePreset);
    auto line = fieldRow(i18n::tr("settings.sound.preset"));
    line->addChild(
        ui::select({
            .options = presets,
            .selectedIndex = selected == presets.end() ? 0U : static_cast<std::size_t>(selected - presets.begin()),
            .clearSelection = selected == presets.end(),
            .placeholder = i18n::tr("settings.sound.choose-preset"),
            .notifyOnReselect = true,
            .width = width,
            .height = Style::controlHeight,
            .onSelectionChanged = [this, input](std::size_t, std::string_view preset) {
              const std::array args{input ? wire::input : wire::output, preset};
              if (!desktop::ipc::command(
                      desktop::ipc::socketPath(), desktop::ipc::cmd::effectsProfileSet, args, {}, Clock::now() + 2s
                  )) {
                m_page.toast.show(i18n::tr("settings.sound.preset-error"), Notice::Error);
              }
              m_page.requestBody(true);
            },
        })
    );
    group.addChild(std::move(line));
  }

} // namespace pollen
