#pragma once

#include "conversation.h"
#include "core/poll_source.h"

#include <chrono>
#include <string>
#include <string_view>

namespace greeter {
  struct Session;

  class GreetdClient final : public PollSource {
  public:
    explicit GreetdClient(Conversation conversation);
    ~GreetdClient() override;
    GreetdClient(const GreetdClient&) = delete;
    GreetdClient& operator=(const GreetdClient&) = delete;

    bool start(std::string_view username, const Session& session);
    bool answer(std::string_view text);
    void cancel();
    [[nodiscard]] bool starting() const;

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    enum class Stage { Idle, Create, Prompt, Answer, Drain, Cancel, Start };
    using Clock = std::chrono::steady_clock;

    void doAddPollFds(std::vector<pollfd>& fds) override;
    void request(Stage stage, std::string_view payload);
    void beginWrite(Stage stage);
    void clearOutput();
    void disconnect();
    void fail();
    void receive();
    void handleReply(std::string_view payload);

    Conversation m_conversation;
    int m_fd = -1;
    Stage m_stage = Stage::Idle;
    Clock::time_point m_deadline;
    std::string m_create, m_start;
    std::string m_output, m_input;
    std::size_t m_offset = 0;
  };
} // namespace greeter
