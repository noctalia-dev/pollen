#include "umbriel/event_stream.h"

#include "core/log.h"
#include "umbriel-ipc/client.h"
#include "umbriel/desktop_state.h"

#include <chrono>
#include <nlohmann/json.hpp>
#include <utility>

namespace umbriel {
  namespace {
    constexpr Logger kLog("umbriel_events");
  }

  EventStream::EventStream(DesktopState& state)
      : m_connection(
            {"windows", "overview", "keyboard_layout", "workspaces", "submap"},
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

  void EventStream::setXwaylandSettings(std::string font, std::string iconTheme) {
    if (m_font == font && m_iconTheme == iconTheme) {
      return;
    }
    m_font = std::move(font);
    m_iconTheme = std::move(iconTheme);
    if (m_connection.fd() >= 0) {
      publishXwaylandSettings();
    }
  }

  void EventStream::publishXwaylandSettings() {
    namespace ipc = pollen::umbriel::ipc;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    if (const auto reply = ipc::xwaylandSettings(ipc::socketPath(), m_font, m_iconTheme, deadline); !reply) {
      kLog.debug("Xwayland settings unavailable: {}", reply.error());
    }
  }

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
      // A new compositor connection has no record of the desktop's current settings.
      if (m_connection.fd() >= 0) {
        publishXwaylandSettings();
      }
    } else if (startIdx < fds.size() && fds[startIdx].fd == fd) {
      m_connection.dispatch(fds[startIdx].revents);
    }
  }
} // namespace umbriel
