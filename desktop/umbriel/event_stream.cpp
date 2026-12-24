#include "umbriel/event_stream.h"

#include "core/log.h"
#include "umbriel/desktop_state.h"

#include <nlohmann/json.hpp>

namespace umbriel {
  namespace {
    constexpr Logger kLog("umbriel_events");
  }

  EventStream::EventStream(DesktopState& state)
      : m_connection(
            {"windows", "overview", "keyboard_layout", "workspaces"},
            [&state](std::string_view event, nlohmann::json&& data) {
              if (event == "reset") {
                state.reset();
              } else if (event == "error") {
                kLog.warn("Umbriel rejected the desktop subscription: {}", data.dump());
              } else {
                state.handleEvent(event, data);
              }
              return true;
            }
        ) {}

  int EventStream::pollTimeoutMs() const { return m_connection.pollTimeoutMs(); }

  void EventStream::doAddPollFds(std::vector<pollfd>& fds) {
    if (const int fd = m_connection.fd(); fd >= 0) {
      fds.push_back({fd, POLLIN, 0});
    }
  }

  void EventStream::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    const int fd = m_connection.fd();
    if (fd < 0) {
      m_connection.dispatch(0);
    } else if (startIdx < fds.size() && fds[startIdx].fd == fd) {
      m_connection.dispatch(fds[startIdx].revents);
    }
  }
} // namespace umbriel
