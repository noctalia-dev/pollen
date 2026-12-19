#pragma once

#include "core/poll_source.h"
#include "ipc/server.h"

class DesktopIpcPollSource final : public PollSource {
public:
  explicit DesktopIpcPollSource(pollen::desktop::DesktopIpcServer& server) : m_server(server) {}

  int pollTimeoutMs() const override { return m_server.pollTimeoutMs(); }

  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override { m_server.dispatchPoll(fds, startIdx); }

protected:
  void doAddPollFds(std::vector<pollfd>& fds) override { m_server.addPollFds(fds); }

private:
  pollen::desktop::DesktopIpcServer& m_server;
};
