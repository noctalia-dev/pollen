#pragma once

#include "conversation.h"
#include "core/poll_source.h"

#include <cstdint>
#include <string>
#include <sys/types.h>

namespace greeter {
  class PamClient final : public PollSource {
  public:
    explicit PamClient(Conversation conversation);
    ~PamClient() override;
    PamClient(const PamClient&) = delete;
    PamClient& operator=(const PamClient&) = delete;

    bool start();
    bool login(std::string_view username, std::string_view session);
    bool starting() const { return m_state == State::Starting && m_socket >= 0; }
    void activity();
    bool answer(std::string_view value);
    void cancel();

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    enum class State { Messages, Question, Starting, Exit };
    void doAddPollFds(std::vector<pollfd>& fds) override;
    void finish(Message result);

    Conversation m_conversation;
    std::string m_session;
    State m_state = State::Messages;
    pid_t m_child = -1;
    int m_socket = -1;
    int m_pidFd = -1;
    std::int64_t m_deadline = 0;
  };
} // namespace greeter
