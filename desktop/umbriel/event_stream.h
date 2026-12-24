#pragma once

#include "core/poll_source.h"
#include "umbriel-ipc/event_connection.h"

#include <string>

namespace umbriel {
  class DesktopState;

  class EventStream final : public PollSource {
  public:
    explicit EventStream(DesktopState& state);
    void setXwaylandSettings(std::string font, std::string iconTheme);
    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;
    void publishXwaylandSettings();
    pollen::umbriel::ipc::EventConnection m_connection;
    std::string m_font;
    std::string m_iconTheme;
  };
} // namespace umbriel
