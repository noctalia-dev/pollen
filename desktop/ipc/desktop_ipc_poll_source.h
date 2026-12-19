#pragma once

#include "core/poll_source.h"
#include "ipc/server.h"

class DesktopIpcPollSource final : public PollSource {
public:
  explicit DesktopIpcPollSource(pollen::desktop::DesktopIpcServer& server) : m_server(server) {}

  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override {
    if (m_server.fd() >= 0 && (fds[startIdx].revents & POLLIN) != 0) {
      while (m_server.acceptOnce()) {
      }
    }
  }

protected:
  void doAddPollFds(std::vector<pollfd>& fds) override {
    if (m_server.fd() >= 0) {
      fds.push_back({.fd = m_server.fd(), .events = POLLIN, .revents = 0});
    }
  }

private:
  pollen::desktop::DesktopIpcServer& m_server;
};
