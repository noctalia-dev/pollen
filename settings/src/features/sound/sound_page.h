#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "features/sound/audio_test.h"
#include "platform/service_state.h"
#include "pollen-desktop-ipc/audio.h"

#include <memory>
#include <optional>

class Flex;
class Node;
class ProgressBar;

namespace pollen {
  class SoundPage {
  public:
    explicit SoundPage(PageHost page);
    void addControls(Flex& content, std::unique_ptr<Node> volumeLimit);
    void refresh() { m_state.refresh(); }
    void forget();

  private:
    void show();
    bool visible() const;
    using Endpoint = desktop::ipc::audio::Endpoint;
    using Device = desktop::ipc::audio::Device;
    using Action = desktop::ipc::audio::Action;

    Flex& addField(Flex& group, std::string_view title, std::string_view hint = {});
    // Returns the selected device if it is available for testing.
    std::optional<Device> addEndpoint(Flex& group, bool input, const Endpoint& endpoint);
    void addHardwareChoice(
        Flex& group, std::string_view title, desktop::ipc::audio::Selector selector, std::uint64_t serial,
        const desktop::ipc::audio::Choices& choices
    );
    void addPresets(Flex& group, bool input, const Endpoint& endpoint);
    void addBalance(Flex& group, const Endpoint& endpoint, const Device& device);
    void addSystemSounds(Flex& group, int percent);
    void addSpeakers(Flex& group, const Endpoint& endpoint, const Device& device);
    void addMicrophoneTest(Flex& group, const Endpoint& endpoint);
    void startTest(AudioTest::Kind kind, std::uint64_t serial);
    void stopTest();
    void updateTest();
    void send(const Action& action);
    void queueSlider(Action action);
    void flushSlider();

    PageHost m_page;
    ServiceState<std::optional<desktop::ipc::audio::Status>> m_state;
    std::optional<desktop::ipc::audio::Status> m_status; // As shown.
    bool m_loading = true;
    std::optional<Action> m_pendingSlider;
    Timer m_sliderTimer;
    std::optional<AudioTest> m_test;
    ProgressBar* m_meter = nullptr;
    std::int32_t m_testPort = -1;
    Timer m_testTimer;
  };
} // namespace pollen
