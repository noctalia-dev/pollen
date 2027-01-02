#pragma once

#include "auth/attempt.h"
#include "conversation.h"
#include "core/poll_source.h"

#include <cstdint>
#include <string>
#include <sys/types.h>
#include <vector>

namespace greeter {
  class PamClient final : public PollSource {
  public:
    explicit PamClient(Conversation conversation);
    ~PamClient() override;
    PamClient(const PamClient&) = delete;
    PamClient& operator=(const PamClient&) = delete;

    bool start(bool fingerprint = false);
    bool startFace();
    static const char* loginSocket();
    bool login(std::string_view username, std::string_view session);
    bool starting() const { return m_primary.starting(); }
    void activity();
    bool answer(std::string_view value);
    void cancel();

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;

    class Channel {
    public:
      explicit Channel(Conversation conversation);
      ~Channel();
      bool start(const char* option = nullptr);
      bool running() const { return m_socket >= 0; }
      bool login(std::string_view username, std::string_view session);
      bool requestFace();
      bool starting() const { return m_state == State::Starting && m_socket >= 0; }
      bool question() const { return m_state == State::Question; }
      void activity();
      bool answer(std::string_view value);
      void cancel();
      int pollTimeoutMs() const;
      void addPollFds(std::vector<pollfd>& fds);
      // Abandoned helpers are polled until they exit, so none is left a zombie.
      void addRetiredFds(std::vector<pollfd>& fds) const;
      void reapRetired();
      void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx);

    private:
      enum class State { Messages, Question, Starting, Exit };
      void finish(Message result);

      struct Retired {
        pid_t child;
        int pidFd;
      };

      Conversation m_conversation;
      std::string m_session;
      bool m_facePending = false;
      State m_state = State::Messages;
      pid_t m_child = -1;
      int m_socket = -1;
      int m_pidFd = -1;
      bool m_scan = false;
      std::int64_t m_deadline = 0;
      // An answer went to the helper and PAM has not returned a verdict yet.
      bool m_verifying = false;
      std::vector<Retired> m_retired;
    };

    Conversation m_conversation;
    Channel m_primary;
    Channel m_fingerprint;
    Channel m_face;
    enum class Face { Idle, Unlock, Login };
    Face m_faceAttempt = Face::Idle;
    pam::AttemptClock m_clock;
    int m_terminal = -1;
    void closeTerminal();
    void scanMessage(Channel& scan, Message kind, std::string_view text);
  };
} // namespace greeter
