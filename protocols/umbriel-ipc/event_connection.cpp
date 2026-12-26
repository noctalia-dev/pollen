#include "event_connection.h"

#include "client.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace pollen::umbriel::ipc {
  namespace {
    using nlohmann::json;
    constexpr auto kInitial = std::chrono::seconds(1);
    constexpr auto kMaxBackoff = std::chrono::seconds(30);
    constexpr std::size_t kMaxLine = 1024 * 1024;
  } // namespace

  EventConnection::EventConnection(const std::vector<std::string>& events, Delivery delivery)
      : m_request(json{{"cmd", "subscribe"}, {"events", events}}.dump() + '\n'), m_delivery(std::move(delivery)) {
    subscribe();
  }

  EventConnection::~EventConnection() {
    if (m_fd >= 0) {
      close(m_fd);
    }
  }

  int EventConnection::pollTimeoutMs() const {
    if (m_fd >= 0) {
      return -1;
    }
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(m_nextAttempt - Clock::now());
    return static_cast<int>(std::max(left, std::chrono::milliseconds::zero()).count());
  }

  void EventConnection::retry() {
    m_nextAttempt = Clock::now() + m_backoff;
    m_backoff = std::min(m_backoff * 2, kMaxBackoff);
  }

  void EventConnection::subscribe() {
    if (m_resetPending && !m_delivery("reset", nullptr)) {
      m_nextAttempt = Clock::now() + kInitial;
      return;
    }
    m_resetPending = false;
    const int socket = connectSocket();
    if (socket < 0) {
      retry();
      return;
    }
    // The entire subscription fits on a fresh socket. Retry a stalled handshake on a new connection.
    std::string_view remaining(m_request);
    while (!remaining.empty()) {
      const auto n = send(socket, remaining.data(), remaining.size(), MSG_NOSIGNAL);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n <= 0) {
        close(socket);
        retry();
        return;
      }
      remaining.remove_prefix(static_cast<std::size_t>(n));
    }
    m_fd = socket;
  }

  void EventConnection::dispatch(short revents) {
    if (m_fd < 0) {
      if (Clock::now() >= m_nextAttempt) {
        subscribe();
      }
      return;
    }
    if (!revents) {
      return;
    }
    // A rejection or final event can arrive together with the hangup.
    if ((revents & (POLLIN | POLLHUP | POLLERR)) && readEvents() && !(revents & (POLLHUP | POLLERR))) {
      return;
    }
    close(m_fd);
    m_fd = -1;
    m_partial.clear();
    if (m_resetPending) {
      // Queue pressure is not a compositor failure. Give the consumer time to drain.
      m_nextAttempt = Clock::now() + kInitial;
    } else {
      retry();
      m_resetPending = !m_delivery("reset", nullptr);
    }
  }

  bool EventConnection::readEvents() {
    std::array<char, 8192> buffer;
    for (;;) {
      const auto n = recv(m_fd, buffer.data(), buffer.size(), 0);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n <= 0) {
        return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
      }
      std::string_view chunk(buffer.data(), static_cast<std::size_t>(n));
      while (!chunk.empty()) {
        const auto end = chunk.find('\n');
        const auto part = chunk.substr(0, end);
        if (m_partial.size() + part.size() > kMaxLine) {
          return false;
        }
        if (!m_partial.empty() || end == chunk.npos) {
          m_partial.append(part);
        }
        if (end == chunk.npos) {
          break;
        }
        if (!handleLine(m_partial.empty() ? part : std::string_view(m_partial))) {
          return false;
        }
        m_partial.clear();
        chunk.remove_prefix(end + 1);
      }
    }
  }

  bool EventConnection::handleLine(std::string_view line) {
    auto message = json::parse(line, nullptr, false);
    if (!message.is_object()) {
      return false;
    }
    if (auto error = message.find("err"); error != message.end()) {
      // A rejected subscription always resets, even if the consumer cannot accept the reason.
      (void)m_delivery("error", error->is_string() ? std::move(*error) : json(error->dump()));
      return false;
    }
    const auto event = message.find("event");
    if (event == message.end() || !event->is_string()) {
      return message.contains("ok");
    }
    const auto data = message.find("data");
    m_resetPending =
        !m_delivery(event->get_ref<const std::string&>(), data == message.end() ? json() : std::move(*data));
    if (!m_resetPending) {
      m_backoff = kInitial;
    }
    return !m_resetPending;
  }

  EventConnection subscribeLock(std::function<void(std::optional<LockSnapshot>)> changed) {
    constexpr auto eventName = "session_lock";
    return EventConnection(
        {eventName},
        [changed = std::move(changed),
         last = std::optional<LockSnapshot>{}](std::string_view event, json&& data) mutable {
          const auto next = parseLockSnapshot(data);
          if (event != eventName || !next) {
            last.reset();
            changed(std::nullopt);
            return event == "reset" || event == "error";
          }
          // Ignore older cycles and repeated or out-of-order transitions within a cycle.
          if (last && next->id < last->id) {
            return true;
          }
          if (last
              && next->id == last->id
              && (next->state == last->state
                  || last->state == LockState::Unlocked
                  || next->state == LockState::Pending)) {
            return true;
          }
          last = *next;
          changed(last);
          return true;
        }
    );
  }
} // namespace pollen::umbriel::ipc
