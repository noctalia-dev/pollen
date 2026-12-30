#pragma once

#include "core/poll_source.h"

#include <functional>

namespace pollen::desktop::recovery {

  // The supervised Desktop and the recovery panel take turns serving this socket.
  class RestartListener final : public PollSource {
  public:
    explicit RestartListener(std::function<void()> onRestart);
    ~RestartListener() override;
    RestartListener(const RestartListener&) = delete;
    RestartListener& operator=(const RestartListener&) = delete;

    [[nodiscard]] int fd() const { return m_fd; }
    void acceptRequest();
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;

    std::function<void()> m_onRestart;
    int m_fd;
  };

  void requestRestart();
  [[nodiscard]] bool takeSkipPlugins();

} // namespace pollen::desktop::recovery
