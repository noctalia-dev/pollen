#pragma once

#include "conversation.h"
#include "core/poll_source.h"

#include <cstdint>
#include <sys/types.h>

namespace greeter {
  class PamClient final : public PollSource {
  public:
    explicit PamClient(Conversation conversation);
    ~PamClient() override;
    PamClient(const PamClient&) = delete;
    PamClient& operator=(const PamClient&) = delete;

    bool start();
    void activity();
    bool answer(std::string_view value);
    void cancel();

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    enum class State { Messages, Question, Exit };
    void doAddPollFds(std::vector<pollfd>& fds) override;
    void finish(Message result);

    Conversation m_conversation;
    State m_state = State::Messages;
    pid_t m_child = -1;
    int m_socket = -1;
    int m_pidFd = -1;
    std::int64_t m_deadline = 0;
  };
} // namespace greeter
