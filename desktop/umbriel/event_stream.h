#pragma once

#include "core/poll_source.h"
#include "umbriel-ipc/event_connection.h"

namespace umbriel {
  class DesktopState;

  class EventStream final : public PollSource {
  public:
    explicit EventStream(DesktopState& state);
    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;
    pollen::umbriel::ipc::EventConnection m_connection;
  };
} // namespace umbriel
