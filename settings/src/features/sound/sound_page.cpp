#include "features/sound/sound_page.h"

#include "app/toast.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/controls/progress_bar.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/option_section.h"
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

    template <class Item> std::string choiceLabel(const std::vector<Item>& items, const Item& item) {
      const bool duplicate = std::ranges::count(items, item.label, &Item::label) > 1;
      return duplicate ? item.label + " · " + item.name : item.label;
    }

    bool applyAudio(const wire::Action& change) {
      auto reply = desktop::ipc::audioAction(desktop::ipc::socketPath(), change, Clock::now() + 150ms);
      return reply && reply->get<bool>();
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
    if (!applyAudio(request)) {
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
      if (m_test->serial() != endpoint.serial || m_testPort != endpoint.ports.active) {
        stopTest();
      }
    }

    auto header = row(Style::spaceSm);
    header->setMinHeight(Style::controlHeightSm);
    auto title = sectionTitle(i18n::tr("settings.sound.devices"));
    title->setFlexGrow(1);
    header->addChild(std::move(title));
    auto summary = column(0);
    const auto output = addEndpoint(*summary, false, m_status->output);
    const auto input = addEndpoint(*summary, true, m_status->input);
    auto mixer = linkRow(icon("adjustments-horizontal"), i18n::tr("settings.sound.mixer"), [this] {
      constexpr std::array<std::string_view, 2> args{desktop::ipc::control_center::panel, wire::tab};
      if (!desktop::ipc::command(
              desktop::ipc::socketPath(), desktop::ipc::cmd::panelOpen, args, {}, Clock::now() + 2s
          )) {
        m_page.toast.show(i18n::tr("settings.sound.mixer-error"), Notice::Error);
      }
    });
    mixer->setTabFocusKey("sound.mixer");
    summary->addChild(std::move(mixer));
    const bool speakers = output && m_status->output.speakers != wire::Speakers::Other;
    const bool mic = input && m_status->input.serial != 0;
    const bool presets = !m_status->output.presets.empty() || !m_status->input.presets.empty();
    std::function<void(Flex&)> more;
    if (speakers || mic || presets || !m_status->cards.empty()) {
      more = [this, output, speakers, mic, presets, status = *m_status](Flex& body) {
        if (speakers || mic) {
          auto& tests = subgroup(body, i18n::tr("settings.sound.tests"));
          if (speakers) {
            addSpeakers(tests, status.output, *output);
          }
          if (mic) {
            addMicrophoneTest(tests, status.input);
          }
        }
        if (presets) {
          auto& effects = subgroup(body, i18n::tr("settings.sound.presets"));
          addPresets(effects, false, status.output);
          addPresets(effects, true, status.input);
        }
        if (!status.cards.empty()) {
          auto& group = subgroup(body, i18n::tr("settings.sound.profiles"));
          for (const auto& device : status.cards) {
            addHardwareChoice(
                group, choiceLabel(status.cards, device), wire::Selector::Profile, device.serial, device.profiles
            );
          }
        }
      };
    }
    addOptionSection(
        content, m_page.navigation, page(m_page.navigation.location().page), std::move(header), std::move(summary),
        std::move(more), [this] {
          if (m_test) {
            stopTest();
            m_page.requestBody(true);
          }
        }
    );
    if (m_test && m_test->kind() == AudioTest::Kind::Microphone && !m_meter) {
      stopTest();
    }
  }

  Flex& SoundPage::addField(Flex& group, std::string_view title) {
    const bool narrow = m_page.layout.width < 650.F;
    auto line = narrow ? column(Style::spaceSm) : fieldRow(title);
    if (narrow) {
      line->setPadding(Style::spaceMd);
      line->addChild(text(title, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold, 0));
    }
    const float width = narrow ? m_page.layout.width - 2 * (Style::spaceMd + kSectionInset)
                               : std::min(400.F, m_page.layout.width * 0.6F);
    auto controls = row(Style::spaceSm);
    controls->setSize(width, Style::controlHeight);
    controls->setJustify(FlexJustify::End);
    auto& result = *controls;
    line->addChild(std::move(controls));
    group.addChild(std::move(line));
    return result;
  }

  std::optional<SoundPage::Device> SoundPage::addEndpoint(Flex& group, bool input, const Endpoint& endpoint) {
    const auto& devices = endpoint.devices;
    if (devices.empty()) {
      group.addChild(infoBox(i18n::tr(input ? "settings.sound.no-input" : "settings.sound.no-output")));
      return std::nullopt;
    }

    const auto active = std::ranges::find(devices, endpoint.defaultId, &Device::id);
    StringList labels;
    for (const auto& device : devices) {
      labels.push_back(choiceLabel(devices, device));
    }
    auto& controls = addField(group, i18n::tr(input ? "settings.sound.input-device" : "settings.sound.output-device"));
    controls.addChild(
        ui::select({
            .options = std::move(labels),
            .selectedIndex = active == devices.end() ? 0U : static_cast<std::size_t>(active - devices.begin()),
            .clearSelection = active == devices.end(),
            .placeholder = i18n::tr("settings.sound.choose"),
            .width = controls.width(),
            .height = Style::controlHeight,
            .onSelectionChanged = [this, input, devices](std::size_t index, std::string_view) {
              const auto& device = devices.at(index);
              send({input, device.id, device.name, wire::Select{}});
            },
        })
    );
    if (active != devices.end()) {
      if (!endpoint.ports.options.empty()) {
        addHardwareChoice(
            group, i18n::tr(input ? "settings.sound.input-port" : "settings.sound.output-port"), wire::Selector::Port,
            endpoint.serial, endpoint.ports
        );
      }
      addVolume(group, input, endpoint, *active);
      if (active->available) {
        return *active;
      }
    }
    return std::nullopt;
  }

  void SoundPage::addHardwareChoice(
      Flex& group, std::string_view title, wire::Selector selector, std::uint64_t serial, const wire::Choices& choices
  ) {
    const auto& options = choices.options;
    const auto active = std::ranges::find(options, choices.active, &wire::Choice::index);
    StringList labels;
    for (const auto& option : options) {
      labels.push_back(choiceLabel(options, option));
    }
    auto& controls = addField(group, title);
    auto picker = ui::select({
        .options = std::move(labels),
        .selectedIndex = active == options.end() ? 0U : static_cast<std::size_t>(active - options.begin()),
        .clearSelection = active == options.end(),
        .placeholder =
            i18n::tr(selector == wire::Selector::Port ? "settings.sound.choose-port" : "settings.sound.choose-profile"),
        .width = controls.width(),
        .height = Style::controlHeight,
        .onSelectionChanged = [this, serial, selector, options](std::size_t index, std::string_view) {
          stopTest();
          const auto& option = options.at(index);
          if (!applyAudio(wire::HardwareChange{selector, serial, option.index, option.name})) {
            m_page.toast.show(i18n::tr("settings.sound.error"), Notice::Error);
          }
          m_page.requestBody(true);
        },
    });
    controls.addChild(std::move(picker));
  }

  void SoundPage::addVolume(Flex& group, bool input, const Endpoint& endpoint, const Device& device) {
    auto& controls = addField(group, i18n::tr(input ? "settings.sound.input-volume" : "settings.sound.output-volume"));
    const bool muted = endpoint.muted;
    const auto* glyph = input ? (muted ? "microphone-off" : "microphone") : (muted ? "volume-off" : "volume");
    auto mute =
        button("", glyph, [this, input, device, muted] { send({input, device.id, device.name, wire::Mute{!muted}}); });
    mute->inputArea()->setTabFocusKey(input ? "sound.mute-input" : "sound.mute-output");
    mute->setTooltip(muteHint(input, muted));
    mute->setSelected(muted);
    mute->setEnabled(device.available);
    controls.addChild(std::move(mute));

    auto label = text(device.available ? std::format("{}%", endpoint.volume) : "—");
    label->setMinWidth(Style::fontSizeBody * 3);
    label->setTextAlign(TextAlign::End);
    controls.addChild(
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
    controls.addChild(std::move(label));
  }

  void SoundPage::addSpeakers(Flex& group, const Endpoint& endpoint, const Device& device) {
    if (endpoint.speakers == wire::Speakers::Stereo) {
      addBalance(group, endpoint, device);
    }
    auto& controls = addField(group, i18n::tr("settings.sound.speakers"));
    auto test = [&](AudioTest::Kind kind, const char* key) {
      auto play = button(
          i18n::tr(key), "volume", [this, kind, serial = endpoint.serial] { startTest(kind, serial); },
          ButtonVariant::Outline, Style::controlHeightSm
      );
      play->inputArea()->setTabFocusKey(key);
      play->setEnabled(!endpoint.muted && endpoint.serial != 0);
      controls.addChild(std::move(play));
    };
    if (endpoint.speakers == wire::Speakers::Mono) {
      test(AudioTest::Kind::Mono, "settings.sound.test-mono");
    } else {
      test(AudioTest::Kind::Left, "settings.sound.test-left");
      test(AudioTest::Kind::Right, "settings.sound.test-right");
    }
  }

  void SoundPage::addBalance(Flex& group, const Endpoint& endpoint, const Device& device) {
    auto& controls = addField(group, i18n::tr("settings.sound.balance"));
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
    controls.addChild(text(i18n::tr("settings.sound.left"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    controls.addChild(std::move(balance));
    controls.addChild(text(i18n::tr("settings.sound.right"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    controls.addChild(std::move(center));
  }

  void SoundPage::addMicrophoneTest(Flex& group, const Endpoint& endpoint) {
    const bool running = m_test && m_test->kind() == AudioTest::Kind::Microphone;
    auto& controls = addField(group, i18n::tr("settings.sound.mic-level"));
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
    if (running) {
      controls.addChild(ui::progressBar({.out = &m_meter, .progress = 0.F, .height = 8.F, .flexGrow = 1.F}));
    }
    controls.addChild(std::move(toggle));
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
    m_testPort = (input ? current->input : current->output).ports.active;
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

  void SoundPage::addPresets(Flex& group, bool input, const Endpoint& endpoint) {
    const auto& presets = endpoint.presets;
    if (presets.empty()) {
      return;
    }
    const auto selected = std::ranges::find(presets, endpoint.activePreset);
    auto& controls = addField(group, i18n::tr(input ? "settings.sound.input" : "settings.sound.output"));
    controls.addChild(
        ui::select({
            .options = presets,
            .selectedIndex = selected == presets.end() ? 0U : static_cast<std::size_t>(selected - presets.begin()),
            .clearSelection = selected == presets.end(),
            .placeholder = i18n::tr("settings.sound.choose-preset"),
            .notifyOnReselect = true,
            .width = controls.width(),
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
  }

} // namespace pollen
