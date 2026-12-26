#include "login/greetd_client.h"

#include "login/sessions.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace greeter {
  namespace {
    using nlohmann::json;
    constexpr std::size_t kMaxPayload = 1024 * 1024;
    constexpr auto kHeader = sizeof(std::uint32_t);
    constexpr auto kCancel = R"({"type":"cancel_session"})";

    int connectGreetd() {
      const char* path = std::getenv("GREETD_SOCK");
      sockaddr_un address{.sun_family = AF_UNIX};
      if (!path || *path != '/' || std::strlen(path) >= sizeof(address.sun_path)) {
        return -1;
      }
      std::memcpy(address.sun_path, path, std::strlen(path) + 1);
      const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      if (fd < 0) {
        return -1;
      }
      ucred peer{};
      socklen_t size = sizeof(peer);
      if (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
          || ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
          || size != sizeof(peer)
          || (peer.uid != 0 && peer.uid != ::geteuid())) {
        ::close(fd);
        return -1;
      }
      return fd;
    }

    bool wouldBlock() { return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK; }
  } // namespace

  GreetdClient::GreetdClient(Conversation conversation) : m_conversation(std::move(conversation)) {}
  GreetdClient::~GreetdClient() { disconnect(); }

  bool GreetdClient::start(std::string_view username, const Session& session) {
    if ((m_stage != Stage::Idle && m_stage != Stage::Cancel && m_stage != Stage::Drain)
        || !m_create.empty()
        || username.empty()
        || username.size() > kMaxPayload
        || username.contains('\0')
        || session.cmd.empty()
        || session.cmd.front().empty()) {
      return false;
    }
    try {
      m_create = json{{"type", "create_session"}, {"username", username}}.dump();
      m_start = json{{"type", "start_session"}, {"cmd", session.cmd}, {"env", session.env}}.dump();
    } catch (const json::type_error&) {
      cancel();
      return false;
    }
    if (m_create.size() > kMaxPayload || m_start.size() > kMaxPayload) {
      cancel();
      return false;
    }
    if (m_stage == Stage::Idle) {
      m_fd = connectGreetd();
      if (m_fd < 0) {
        disconnect();
        return false;
      }
      request(Stage::Create, m_create);
      m_create.clear();
    }
    return true;
  }

  bool GreetdClient::answer(std::string_view text) {
    if (m_stage != Stage::Prompt) {
      return false;
    }
    if (text.size() > kMaxPayload
        || (!text.empty() && !g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr))) {
      cancel();
      return false;
    }

    // Encode directly in the wipeable frame. A JSON value or a growing string would leave copies behind.
    constexpr std::string_view prefix = R"({"type":"post_auth_message_response","response":")";
    constexpr std::string_view suffix = R"("})";
    std::size_t size = prefix.size() + suffix.size();
    for (char ch : text) {
      size += static_cast<unsigned char>(ch) < 0x20 ? 6U : (ch == '"' || ch == '\\') ? 2U : 1U;
    }
    if (size > kMaxPayload) {
      cancel();
      return false;
    }
    m_output.reserve(kHeader + size);
    m_output.resize(kHeader);
    m_output += prefix;
    for (char ch : text) {
      const auto byte = static_cast<unsigned char>(ch);
      if (byte < 0x20) {
        constexpr std::string_view hex = "0123456789abcdef";
        m_output += "\\u00";
        m_output += hex[byte >> 4];
        m_output += hex[byte & 15];
      } else {
        if (ch == '"' || ch == '\\') {
          m_output += '\\';
        }
        m_output += ch;
      }
    }
    m_output += suffix;
    beginWrite(Stage::Answer);
    return true;
  }

  bool GreetdClient::starting() const { return m_stage == Stage::Start && (m_output.empty() || m_offset != 0); }

  void GreetdClient::cancel() {
    if (starting()) {
      return;
    }
    m_create.clear();
    m_start.clear();
    if (m_stage == Stage::Idle || m_stage == Stage::Cancel || m_stage == Stage::Drain) {
      return;
    }
    if (m_stage == Stage::Prompt) {
      request(Stage::Cancel, kCancel);
    } else if (m_output.empty()) {
      // Replies have no IDs. Never use the old account's success for the new one (login_test).
      m_stage = Stage::Drain;
    } else if (m_stage == Stage::Create || m_offset != 0) {
      // No session yet, or an incomplete stream frame that cannot be replaced with cancel.
      disconnect();
    } else {
      clearOutput();
      request(Stage::Cancel, kCancel);
    }
  }

  void GreetdClient::request(Stage stage, std::string_view payload) {
    m_output.resize(kHeader);
    m_output += payload;
    beginWrite(stage);
  }

  void GreetdClient::beginWrite(Stage stage) {
    const auto size = static_cast<std::uint32_t>(m_output.size() - kHeader);
    std::memcpy(m_output.data(), &size, kHeader);
    m_offset = 0;
    m_stage = stage;
    m_deadline = Clock::now() + std::chrono::seconds(60);
  }

  void GreetdClient::clearOutput() {
    ::explicit_bzero(m_output.data(), m_output.size());
    m_output.clear();
  }

  void GreetdClient::disconnect() {
    if (m_fd >= 0) {
      ::close(m_fd);
      m_fd = -1;
    }
    clearOutput();
    m_input.clear();
    m_create.clear();
    m_start.clear();
    m_stage = Stage::Idle;
  }

  void GreetdClient::fail() {
    const bool cancelled = (m_stage == Stage::Cancel || m_stage == Stage::Drain) && m_create.empty();
    disconnect();
    if (!cancelled) {
      m_conversation(Message::Failed, {});
    }
  }

  void GreetdClient::doAddPollFds(std::vector<pollfd>& fds) {
    if (m_fd >= 0) {
      fds.push_back({m_fd, static_cast<short>(m_output.empty() ? POLLIN : POLLIN | POLLOUT), 0});
    }
  }

  int GreetdClient::pollTimeoutMs() const {
    if (m_stage == Stage::Idle || m_stage == Stage::Prompt) {
      return -1;
    }
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(m_deadline - Clock::now());
    return static_cast<int>(std::max(remaining, std::chrono::milliseconds::zero()).count());
  }

  void GreetdClient::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (pollTimeoutMs() == 0) {
      fail();
      return;
    }
    if (m_fd < 0 || startIdx >= fds.size() || fds[startIdx].fd != m_fd || !fds[startIdx].revents) {
      return;
    }
    const auto events = fds[startIdx].revents;
    if (m_output.empty() && m_stage != Stage::Prompt && (events & POLLIN)) {
      receive();
      return;
    }
    // A reply before a complete request is unsolicited, even if it looks like success.
    if ((events & (POLLERR | POLLHUP | POLLNVAL | POLLIN)) || !(events & POLLOUT) || m_output.empty()) {
      fail();
      return;
    }
    const auto n = ::send(m_fd, m_output.data() + m_offset, m_output.size() - m_offset, MSG_NOSIGNAL);
    if (n < 0 && wouldBlock()) {
      return;
    }
    if (n <= 0) {
      fail();
      return;
    }
    m_offset += static_cast<std::size_t>(n);
    if (m_offset == m_output.size()) {
      clearOutput();
      m_input.resize(kHeader);
      m_offset = 0;
    }
  }

  void GreetdClient::receive() {
    const auto n = ::recv(m_fd, m_input.data() + m_offset, m_input.size() - m_offset, 0);
    if (n < 0 && wouldBlock()) {
      return;
    }
    if (n <= 0) {
      fail();
      return;
    }
    m_offset += static_cast<std::size_t>(n);
    if (m_offset != m_input.size()) {
      return;
    }
    if (m_offset == kHeader) {
      std::uint32_t length;
      std::memcpy(&length, m_input.data(), kHeader);
      if (length == 0 || length > kMaxPayload) {
        fail();
        return;
      }
      m_input.resize(kHeader + length);
      return;
    }
    handleReply(std::string_view(m_input).substr(kHeader));
  }

  void GreetdClient::handleReply(std::string_view payload) {
    std::size_t keys = 0;
    const auto reply = json::parse(
        payload,
        [&keys](int, json::parse_event_t event, json&) {
          keys += event == json::parse_event_t::key;
          return true;
        },
        false
    );
    if (!reply.is_object() || payload.contains('\0') || keys != reply.size()) {
      fail();
      return;
    }
    const auto type = reply.find("type");
    const bool success = type != reply.end() && *type == "success" && keys == 1;
    const bool error = type != reply.end()
        && *type == "error"
        && keys == 3
        && reply.contains("description")
        && reply.at("description").is_string()
        && reply.contains("error_type")
        && (reply.at("error_type") == "auth_error" || reply.at("error_type") == "error");
    const bool auth = type != reply.end()
        && *type == "auth_message"
        && keys == 3
        && reply.contains("auth_message_type")
        && reply.contains("auth_message")
        && reply.at("auth_message").is_string();
    if (!success && !error && !auth) {
      fail();
      return;
    }
    if (m_stage == Stage::Drain) {
      request(Stage::Cancel, kCancel);
    } else if (m_stage == Stage::Cancel) {
      if (!success) {
        fail();
      } else if (m_create.empty()) {
        disconnect();
      } else {
        request(Stage::Create, m_create);
        m_create.clear();
      }
    } else if (error) {
      m_start.clear();
      request(Stage::Cancel, kCancel);
      m_conversation(Message::Failed, {});
    } else if (m_stage == Stage::Start) {
      disconnect();
      m_conversation(success ? Message::Success : Message::Failed, {});
    } else if (success) {
      request(Stage::Start, m_start);
      m_start.clear();
    } else {
      const auto& kind = reply.at("auth_message_type");
      const auto& message = reply.at("auth_message").get_ref<const std::string&>();
      if (message.contains('\0')) {
        fail();
      } else if (kind == "info" || kind == "error") {
        request(Stage::Answer, R"({"type":"post_auth_message_response"})");
        m_conversation(kind == "info" ? Message::Info : Message::Error, message);
      } else if (kind == "secret" || kind == "visible") {
        m_stage = Stage::Prompt;
        m_conversation(kind == "secret" ? Message::Secret : Message::Visible, message);
      } else {
        fail();
      }
    }
  }
} // namespace greeter
