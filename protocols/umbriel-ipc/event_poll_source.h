#pragma once

#include "core/poll_source.h"
#include "umbriel-ipc/event_connection.h"

namespace pollen::umbriel::ipc {
  class EventPollSource final : public PollSource {
  public:
    explicit EventPollSource(EventConnection& events) : m_events(events) {}
    int pollTimeoutMs() const override { return m_events.pollTimeoutMs(); }
    void dispatch(const std::vector<pollfd>& fds, std::size_t start) override { m_events.dispatch(fds[start].revents); }

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override { fds.push_back({m_events.fd(), POLLIN, 0}); }
    EventConnection& m_events;
  };
} // namespace pollen::umbriel::ipc
