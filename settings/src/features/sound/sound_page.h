#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "features/sound/audio_test.h"
#include "pollen-desktop-ipc/audio.h"

#include <optional>

class Flex;
class ProgressBar;

namespace pollen {
  class SoundPage {
  public:
    explicit SoundPage(PageHost page);
    void addControls(Flex& content);
    void refresh();
    void forget();

  private:
    using Endpoint = desktop::ipc::audio::Endpoint;
    using Device = desktop::ipc::audio::Device;
    using Request = desktop::ipc::audio::Request;

    void addEndpoint(Flex& group, bool input, const Endpoint& endpoint);
    void addVolume(Flex& group, bool input, const Endpoint& endpoint, const Device& device);
    void addPresets(Flex& group, bool input, const Endpoint& endpoint, float width);
    void addSpeakers(Flex& group, const Endpoint& endpoint, const Device& device);
    void addMicrophoneTest(Flex& group, const Endpoint& endpoint);
    void startTest(AudioTest::Kind kind, std::uint64_t serial);
    void stopTest();
    void updateTest();
    void send(const Request& request);
    void queueSlider(Request request);
    void flushSlider();

    PageHost m_page;
    std::optional<desktop::ipc::audio::Status> m_status;
    bool m_refreshed = false;
    std::optional<Request> m_pendingSlider;
    Timer m_sliderTimer;
    std::optional<AudioTest> m_test;
    ProgressBar* m_meter = nullptr;
    Timer m_testTimer;
  };
} // namespace pollen
