#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "pollen-desktop-ipc/audio.h"

#include <optional>

class Flex;

namespace pollen {
  class SoundPage {
  public:
    explicit SoundPage(PageHost page);
    void addControls(Flex& content);
    void refresh();

  private:
    using Endpoint = desktop::ipc::audio::Endpoint;
    using Device = desktop::ipc::audio::Device;
    using Request = desktop::ipc::audio::Request;

    void addEndpoint(Flex& content, bool input, const Endpoint& endpoint);
    void addVolume(Flex& group, bool input, const Endpoint& endpoint, const Device& device);
    void addPresets(Flex& group, bool input, const Endpoint& endpoint, float width);
    void send(const Request& request);
    void flushVolume();

    PageHost m_page;
    std::optional<desktop::ipc::audio::Status> m_status;
    bool m_refreshed = false;
    std::optional<Request> m_pendingVolume;
    Timer m_volumeTimer;
  };
} // namespace pollen
