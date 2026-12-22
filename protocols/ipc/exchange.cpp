#include "exchange.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <format>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace pollen::ipc {
  namespace {
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t maxReply = 4 * 1024 * 1024;

    struct Socket {
      int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      ~Socket() {
        if (fd >= 0) {
          close(fd);
        }
      }
    };

    bool ready(int fd, short events, Clock::time_point deadline) {
      pollfd descriptor{fd, events, 0};
      for (;;) {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (left.count() <= 0) {
          return false;
        }
        const int result = poll(&descriptor, 1, static_cast<int>(left.count()));
        if (result >= 0 || errno != EINTR) {
          return result > 0 && (descriptor.revents & events);
        }
      }
    }

  } // namespace

  bool sameUser(int fd) {
    ucred peer{};
    socklen_t size = sizeof(peer);
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0
        && size == sizeof(peer)
        && peer.uid == ::geteuid();
  }

  std::expected<std::string, std::string> exchange(
      std::string_view peer, std::string_view path, std::string_view request, Clock::time_point deadline,
      bool requireSameUser
  ) {
    sockaddr_un address{.sun_family = AF_UNIX};
    if (path.empty() || path.size() >= sizeof(address.sun_path)) {
      return std::unexpected(std::format("Invalid {} socket path", peer));
    }
    std::memcpy(address.sun_path, path.data(), path.size());
    Socket stream;
    if (stream.fd < 0 || connect(stream.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
      return std::unexpected(std::format("Cannot connect to {}", peer));
    }
    if (requireSameUser && !sameUser(stream.fd)) {
      return std::unexpected(std::format("Cannot verify {} socket owner", peer));
    }
    while (!request.empty()) {
      if (!ready(stream.fd, POLLOUT, deadline)) {
        return std::unexpected(std::format("{} socket is not writable", peer));
      }
      const auto count = send(stream.fd, request.data(), request.size(), MSG_NOSIGNAL);
      if (count < 0 && (errno == EINTR || errno == EAGAIN)) {
        continue;
      }
      if (count <= 0) {
        return std::unexpected(std::format("Failed to send {} request", peer));
      }
      request.remove_prefix(static_cast<std::size_t>(count));
    }
    std::string reply;
    std::array<char, 8192> buffer;
    while (reply.size() < maxReply && ready(stream.fd, POLLIN, deadline)) {
      const auto count = recv(stream.fd, buffer.data(), buffer.size(), 0);
      if (count < 0 && (errno == EINTR || errno == EAGAIN)) {
        continue;
      }
      if (count <= 0) {
        break;
      }
      const std::string_view part(buffer.data(), static_cast<std::size_t>(count));
      const auto end = part.find('\n');
      reply.append(part.substr(0, end));
      if (end != part.npos && reply.size() <= maxReply) {
        return reply;
      }
    }
    return std::unexpected(std::format("Incomplete or oversized {} reply", peer));
  }

} // namespace pollen::ipc
