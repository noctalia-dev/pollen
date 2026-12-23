#include "features/sound/sound_page.h"

#include "app/toast.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/controls/progress_bar.h"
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
    if (std::holds_alternative<wire::Select>(request.change)) {
      stopTest();
    }
    auto reply = desktop::ipc::audioAction(desktop::ipc::socketPath(), request, Clock::now() + 150ms);
    if (!reply || !reply->get<bool>()) {
      m_page.toast.show(i18n::tr("settings.sound.error"), Notice::Error);
    } else if (m_status) {
      auto& endpoint = request.input ? m_status->input : m_status->output;
      if (const auto* volume = std::get_if<wire::Volume>(&request.change)) {
        endpoint.volume = volume->percent;
        return;
      }
      if (const auto* balance = std::get_if<wire::Balance>(&request.change)) {
        endpoint.balance = balance->percent;
        return;
      }
    }
    m_page.requestBody(true);
  }

  void SoundPage::queueSlider(Request request) {
    m_pendingSlider = std::move(request);
    if (!m_sliderTimer.active()) {
      m_sliderTimer.start(16ms, [this] { flushSlider(); });
    }
  }

  void SoundPage::flushSlider() {
    m_sliderTimer.stop();
    if (auto request = std::exchange(m_pendingSlider, std::nullopt)) {
      send(*request);
    }
  }

  void SoundPage::addControls(Flex& content) {
    if (!std::exchange(m_refreshed, false)) {
      m_status = snapshot();
    }
    if (!m_status) {
      stopTest();
      content.addChild(infoBox(i18n::tr("settings.sound.unavailable")));
      return;
    }
    if (m_test) {
      const auto& endpoint = m_test->kind() == AudioTest::Kind::Microphone ? m_status->input : m_status->output;
      if (m_test->serial() != endpoint.serial) {
        stopTest();
      }
    }

    auto output = column();
    auto header = row();
    header->addChild(sectionTitle(i18n::tr("settings.sound.output")));
    header->addChild(ui::spacer());
    auto mixer = button(
        i18n::tr("settings.sound.mixer"), "adjustments-horizontal",
        [this] {
          constexpr std::array<std::string_view, 2> args{desktop::ipc::control_center::panel, wire::tab};
          if (!desktop::ipc::command(
                  desktop::ipc::socketPath(), desktop::ipc::cmd::panelOpen, args, {}, Clock::now() + 2s
              )) {
            m_page.toast.show(i18n::tr("settings.sound.mixer-error"), Notice::Error);
          }
        },
        ButtonVariant::Outline, Style::controlHeightSm
    );
    mixer->inputArea()->setTabFocusKey("sound.mixer");
    header->addChild(std::move(mixer));
    output->addChild(std::move(header));
    addEndpoint(optionGroup(*output, {}), false, m_status->output);
    content.addChild(std::move(output));
    addEndpoint(optionGroup(content, i18n::tr("settings.sound.input")), true, m_status->input);
    if (m_test && m_test->kind() == AudioTest::Kind::Microphone && !m_meter) {
      stopTest();
    }
  }

  void SoundPage::addEndpoint(Flex& group, bool input, const Endpoint& endpoint) {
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
      if (active->available) {
        if (input && endpoint.serial != 0) {
          addMicrophoneTest(group, endpoint);
        } else if (!input && endpoint.speakers != wire::Speakers::Other) {
          addSpeakers(group, endpoint, *active);
        }
      }
    }
    if (!endpoint.presets.empty()) {
      addPresets(group, input, endpoint, width);
    }
  }

  void SoundPage::addVolume(Flex& group, bool input, const Endpoint& endpoint, const Device& device) {
    auto line = row(Style::spaceMd);
    line->setPadding(0, Style::spaceMd, Style::spaceSm, Style::spaceMd);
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
                  queueSlider({input, device.id, device.name, wire::Volume{percent}});
                },
            .onDragEnd = [this] { flushSlider(); },
        })
    );
    line->addChild(std::move(label));
    group.addChild(std::move(line));
  }

  void SoundPage::addSpeakers(Flex& group, const Endpoint& endpoint, const Device& device) {
    auto line = row(Style::spaceSm);
    line->setPadding(0, Style::spaceMd, Style::spaceSm, Style::spaceMd);
    auto test = [&](AudioTest::Kind kind, const char* key) {
      auto play = button(
          i18n::tr(key), "volume", [this, kind, serial = endpoint.serial] { startTest(kind, serial); },
          ButtonVariant::Outline, Style::controlHeightSm
      );
      play->inputArea()->setTabFocusKey(key);
      play->setEnabled(!endpoint.muted && endpoint.serial != 0);
      line->addChild(std::move(play));
    };
    if (endpoint.speakers == wire::Speakers::Mono) {
      test(AudioTest::Kind::Mono, "settings.sound.test-mono");
    } else {
      auto title =
          text(i18n::tr("settings.sound.balance"), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      if (m_page.layout.width < 525.F) {
        auto heading = row();
        heading->setPadding(0, Style::spaceMd, Style::spaceXs, Style::spaceMd);
        heading->addChild(std::move(title));
        group.addChild(std::move(heading));
      } else {
        line->addChild(std::move(title));
      }
      test(AudioTest::Kind::Left, "settings.sound.test-left");
      auto balance = ui::slider({
          .minValue = -100,
          .maxValue = 100,
          .step = 1,
          .value = endpoint.balance,
          .wheelAdjustEnabled = false,
          .height = Style::controlHeightSm,
          .flexGrow = 1.F,
          .onValueChanged =
              [this, device](double value) {
                queueSlider({false, device.id, device.name, wire::Balance{static_cast<int>(std::lround(value))}});
              },
          .onDragEnd = [this] { flushSlider(); },
      });
      auto center = button(
          "", "refresh",
          [this, slider = balance.get()] {
            slider->setValue(0);
            flushSlider();
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      center->setTooltip(i18n::tr("settings.sound.center"));
      center->inputArea()->setTabFocusKey("sound.center");
      line->addChild(std::move(balance));
      test(AudioTest::Kind::Right, "settings.sound.test-right");
      line->addChild(std::move(center));
    }
    group.addChild(std::move(line));
  }

  void SoundPage::addMicrophoneTest(Flex& group, const Endpoint& endpoint) {
    const bool running = m_test && m_test->kind() == AudioTest::Kind::Microphone;
    auto line = row(Style::spaceMd);
    line->setPadding(0, Style::spaceMd, Style::spaceSm, Style::spaceMd);
    auto toggle = button(
        i18n::tr(running ? "settings.sound.stop" : "settings.sound.test-mic"), running ? "player-stop" : "microphone",
        [this, running, serial = endpoint.serial] {
          if (running) {
            stopTest();
            m_page.requestBody(true);
          } else {
            startTest(AudioTest::Kind::Microphone, serial);
          }
        },
        ButtonVariant::Outline, Style::controlHeightSm
    );
    toggle->inputArea()->setTabFocusKey("sound.test-mic");
    toggle->setEnabled(running || !endpoint.muted);
    line->addChild(std::move(toggle));
    if (running) {
      line->addChild(text(i18n::tr("settings.sound.mic-level"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      line->addChild(ui::progressBar({.out = &m_meter, .progress = 0.F, .height = 8.F, .flexGrow = 1.F}));
    }
    group.addChild(std::move(line));
  }

  void SoundPage::forget() {
    m_meter = nullptr;
    const auto* current = findPage(m_page.navigation.location().page);
    if (!current || current->extra != PageExtra::Sound || !m_page.navigation.query().empty()) {
      stopTest();
    }
  }

  void SoundPage::startTest(AudioTest::Kind kind, std::uint64_t serial) {
    const bool input = kind == AudioTest::Kind::Microphone;
    const bool redraw = m_meter || input;
    stopTest();
    // Device selection may have changed since the page was last refreshed.
    const auto current = snapshot();
    if (!current || (input ? current->input : current->output).serial != serial) {
      m_page.toast.show(i18n::tr("settings.sound.test-error"), Notice::Error);
      m_page.requestBody(true);
      return;
    }
    m_test.emplace(kind, serial);
    m_testTimer.startRepeating(33ms, [this] { updateTest(); });
    if (redraw) {
      m_page.requestBody(true);
    }
  }

  void SoundPage::stopTest() {
    m_testTimer.stop();
    m_test.reset();
    m_meter = nullptr;
  }

  void SoundPage::updateTest() {
    const auto state = m_test->state();
    if (state == AudioTest::State::Finished || state == AudioTest::State::Failed) {
      const bool input = m_test->kind() == AudioTest::Kind::Microphone;
      stopTest();
      if (state == AudioTest::State::Failed) {
        m_page.toast.show(i18n::tr("settings.sound.test-error"), Notice::Error);
      }
      if (input) {
        m_page.requestBody(true);
      }
    } else if (m_meter) {
      const auto peak = std::clamp(m_test->takePeak(), 0.F, 1.F);
      // Map -60 to 0 dBFS onto the bar and let speech peaks decay between updates.
      const auto level = peak > 0.F ? std::max(0.F, 1.F + std::log10(peak) / 3.F) : 0.F;
      const auto next = std::max(level, m_meter->progress() - 0.06F);
      if (next != m_meter->progress()) {
        m_meter->setProgress(next);
        m_page.requestLayout();
      }
    }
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
