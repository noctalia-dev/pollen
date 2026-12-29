#include "features/sound/sound_page.h"

#include "app/toast.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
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

  } // namespace

  SoundPage::SoundPage(PageHost page) : m_page(std::move(page)), m_state(snapshot, [this] { show(); }) {}

  void SoundPage::show() {
    // The next refresh tries again when this one arrives during an edit.
    if ((m_loading || *m_state.latest() != m_status) && visible() && m_page.canRefresh()) {
      m_page.requestBody(true);
    }
  }

  bool SoundPage::visible() const {
    const auto* current = findPage(m_page.navigation.location().page);
    return current && current->extra == PageExtra::Sound && m_page.navigation.query().empty();
  }

  void SoundPage::send(const Action& action) {
    const auto* request = std::get_if<wire::Request>(&action);
    if (request && std::holds_alternative<wire::Select>(request->change)) {
      stopTest();
    }
    const bool applied = applyAudio(action);
    m_state.reread();
    if (!applied) {
      m_page.toast.show(i18n::tr("settings.sound.error"), Notice::Error);
    } else if (m_status) {
      if (const auto* sounds = std::get_if<wire::SystemSounds>(&action)) {
        m_status->systemSounds = sounds->percent;
        return;
      }
      if (const auto* balance = request ? std::get_if<wire::Balance>(&request->change) : nullptr) {
        m_status->output.balance = balance->percent;
        return;
      }
    }
    m_page.requestBody(true);
  }

  void SoundPage::queueSlider(Action action) {
    m_pendingSlider = std::move(action);
    if (!m_sliderTimer.active()) {
      m_sliderTimer.start(16ms, [this] { flushSlider(); });
    }
  }

  void SoundPage::flushSlider() {
    m_sliderTimer.stop();
    if (auto action = std::exchange(m_pendingSlider, std::nullopt)) {
      send(*action);
    }
  }

  void SoundPage::addControls(Flex& content, std::unique_ptr<Node> volumeLimit) {
    m_state.refresh();
    m_loading = !m_state.latest();
    m_status = m_state.latest().value_or(std::nullopt);
    if (!m_status) {
      stopTest();
      content.addChild(infoBox(i18n::tr(m_loading ? "settings.sound.loading" : "settings.sound.unavailable")));
      optionGroup(content, {}).addChild(std::move(volumeLimit));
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
    summary->addChild(std::move(volumeLimit));
    if (m_status->systemSounds >= 0) {
      addSystemSounds(*summary, m_status->systemSounds);
    }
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
        content, m_page, page(m_page.navigation.location().page), std::move(header), std::move(summary),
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

  Flex& SoundPage::addField(Flex& group, std::string_view title, std::string_view hint) {
    const bool narrow = m_page.layout.width < 650.F;
    auto line = narrow ? column(Style::spaceSm) : fieldRow(title, hint);
    if (narrow) {
      padRow(*line);
      line->addChild(copyBlock(title, hint, Style::fontSizeBody));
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
    auto& controls = addField(
        group, i18n::tr(input ? "settings.sound.input-device" : "settings.sound.output-device"),
        i18n::tr(input ? "settings.sound.input-device-hint" : "settings.sound.output-device-hint")
    );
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
              send(wire::Request{input, device.id, device.name, wire::Select{}});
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
          m_state.reread();
          m_page.requestBody(true);
        },
    });
    controls.addChild(std::move(picker));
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
              queueSlider(
                  wire::Request{false, device.id, device.name, wire::Balance{static_cast<int>(std::lround(value))}}
              );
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

  void SoundPage::addSystemSounds(Flex& group, int percent) {
    auto& controls =
        addField(group, i18n::tr("settings.sound.system-sounds"), i18n::tr("settings.sound.system-sounds-hint"));
    auto amount = text(std::format("{}%", percent), Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
    amount->setMinWidth(Style::controlHeight);
    controls.addChild(
        ui::slider({
            .minValue = 0,
            .maxValue = 100,
            .step = 1,
            .value = static_cast<double>(std::min(percent, 100)),
            .wheelAdjustEnabled = false,
            .height = Style::controlHeightSm,
            .flexGrow = 1.F,
            .onValueChanged =
                [this, label = amount.get()](double value) {
                  const int chosen = static_cast<int>(std::lround(value));
                  label->setText(std::format("{}%", chosen));
                  queueSlider(wire::SystemSounds{chosen});
                },
            .onDragEnd = [this] { flushSlider(); },
        })
    );
    controls.addChild(std::move(amount));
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
    if (!visible()) {
      stopTest();
    }
  }

  void SoundPage::startTest(AudioTest::Kind kind, std::uint64_t serial) {
    const bool input = kind == AudioTest::Kind::Microphone;
    const bool redraw = m_meter || input;
    stopTest();
    // Device selection may have changed since the page was built. The test itself fails when the device is gone.
    const auto current = m_state.latest().value_or(std::nullopt);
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
              m_state.reread();
              m_page.requestBody(true);
            },
        })
    );
  }

} // namespace pollen
