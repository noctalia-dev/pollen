#include "ipc/server.h"

#include "ipc/exchange.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/request.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace pollen::desktop {
  namespace {

    using nlohmann::json;
    using Clock = std::chrono::steady_clock;
    constexpr std::size_t kMaxClients = 32;
    constexpr auto kClientTimeout = std::chrono::milliseconds(1000);

  } // namespace

  // Read directly into one bounded allocation. Disconnects and timeouts also destroy partial frames.
  struct DesktopIpcServer::ReadBuffer {
    std::array<char, ipc::kMaxRequestBytes + 1> bytes;
    std::size_t used = 0;
    ~ReadBuffer() { ::explicit_bzero(bytes.data(), used); }
  };

  DesktopIpcServer::DesktopIpcServer(std::string socketPath, IpcService& commands)
      : m_socketPath(std::move(socketPath)), m_commands(commands) {}

  DesktopIpcServer::~DesktopIpcServer() { stop(); }

  std::expected<void, std::string> DesktopIpcServer::start() {
    if (m_fd >= 0) {
      return {};
    }
    sockaddr_un addr{.sun_family = AF_UNIX};
    if (m_socketPath.empty() || m_socketPath.size() >= sizeof(addr.sun_path)) {
      return std::unexpected("invalid IPC socket path");
    }
    std::error_code ec;
    const std::filesystem::path path(m_socketPath);
    if (path.has_parent_path()) {
      std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::memcpy(addr.sun_path, m_socketPath.data(), m_socketPath.size());

    struct stat existing{};
    if (::lstat(m_socketPath.c_str(), &existing) == 0) {
      if (!S_ISSOCK(existing.st_mode)) {
        return std::unexpected("refusing to overwrite non-socket IPC path");
      }
      const int probe = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      if (probe < 0) {
        return std::unexpected(std::string("failed to probe existing IPC socket: ") + std::strerror(errno));
      }
      const int rc = ::connect(probe, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
      const int connErr = errno;
      ::close(probe);
      if (rc == 0 || connErr != ECONNREFUSED) {
        return std::unexpected("IPC socket is already in use");
      }
      if (::unlink(m_socketPath.c_str()) < 0) {
        return std::unexpected(std::string("failed to remove stale IPC socket: ") + std::strerror(errno));
      }
    } else if (errno != ENOENT) {
      return std::unexpected(std::string("failed to stat IPC socket path: ") + std::strerror(errno));
    }

    m_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (m_fd < 0) {
      return std::unexpected("failed to create IPC socket");
    }
    if (::bind(m_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
      const int err = errno;
      stop();
      return std::unexpected(std::string("failed to bind IPC socket: ") + std::strerror(err));
    }
    m_bound = true;
    if (::listen(m_fd, 16) < 0) {
      const int err = errno;
      stop();
      return std::unexpected(std::string("failed to listen on IPC socket: ") + std::strerror(err));
    }
    return {};
  }

  void DesktopIpcServer::stop() {
    for (auto& client : m_clients) {
      if (client.fd >= 0) {
        ::close(client.fd);
      }
    }
    m_clients.clear();
    if (m_fd >= 0) {
      ::close(m_fd);
      m_fd = -1;
    }
    if (m_bound) {
      ::unlink(m_socketPath.c_str());
      m_bound = false;
    }
  }

  void DesktopIpcServer::broadcast(std::string_view frame) {
    for (auto& client : m_clients) {
      if (!client.subscribed || client.fd < 0) {
        continue;
      }
      // Never block the shell or accumulate a backlog. Slow readers reconnect and resync.
      if (client.writing
          || ::send(client.fd, frame.data(), frame.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(frame.size())) {
        ::shutdown(client.fd, SHUT_RDWR);
      }
    }
  }

  void DesktopIpcServer::configChanged() { broadcast("{\"event\":\"config-changed\"}\n"); }

  void DesktopIpcServer::paletteChanged() {
    if (std::ranges::none_of(m_clients, &Client::subscribed)) {
      return;
    }
    if (auto colors = m_commands.dispatch(json{{"cmd", ipc::cmd::themePalette}})) {
      broadcast(json{{"event", "palette-changed"}, {"palette", std::move(*colors)}}.dump() + "\n");
    }
  }

  void DesktopIpcServer::addPollFds(std::vector<pollfd>& fds) const {
    if (m_fd < 0) {
      return;
    }
    fds.push_back({.fd = m_fd, .events = POLLIN, .revents = 0});
    for (const auto& client : m_clients) {
      const short events = client.writing ? POLLOUT : POLLIN;
      fds.push_back({.fd = client.fd, .events = events, .revents = 0});
    }
  }

  int DesktopIpcServer::pollTimeoutMs() const {
    if (m_clients.empty()) {
      return -1;
    }
    const auto now = Clock::now();
    auto earliest = m_clients.front().deadline;
    for (std::size_t i = 1; i < m_clients.size(); ++i) {
      earliest = std::min(earliest, m_clients[i].deadline);
    }
    if (earliest == Clock::time_point::max()) {
      return -1;
    }
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(earliest - now).count();
    return static_cast<int>(std::max<decltype(remaining)>(0, remaining));
  }

  void DesktopIpcServer::acceptPending() {
    for (;;) {
      const int clientFd = ::accept4(m_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      if (clientFd < 0) {
        if (errno == EINTR) {
          continue;
        }
        return;
      }
      if (m_clients.size() >= kMaxClients || !pollen::ipc::sameUser(clientFd)) {
        ::close(clientFd);
        continue;
      }
      m_clients.push_back(Client{.fd = clientFd, .deadline = Clock::now() + kClientTimeout});
    }
  }

  void DesktopIpcServer::handleClientRead(Client& client, bool& closeClient) {
    if (!client.readBuf) {
      client.readBuf = std::make_unique_for_overwrite<ReadBuffer>();
    }
    auto& buf = *client.readBuf;
    for (;;) {
      auto* start = buf.bytes.data() + buf.used;
      const auto n = ::recv(client.fd, start, buf.bytes.size() - buf.used, 0);
      if (n < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return;
        }
        closeClient = true;
        return;
      }
      if (n == 0) {
        closeClient = true;
        return;
      }
      const std::string_view part(start, static_cast<std::size_t>(n));
      buf.used += part.size();
      const auto nl = part.find('\n');
      if (nl == part.npos && buf.used < buf.bytes.size()) {
        continue;
      }
      json reply;
      if (nl == part.npos) {
        reply["err"] = "request too large";
      } else {
        auto req = json::parse(buf.bytes.data(), start + nl, nullptr, false);
        ipc::PasswordGuard wipe{req};
        if (req.size() == 1 && req.contains("cmd") && req["cmd"] == "subscribe") {
          // Reserve capacity for commands even if subscribers stay connected forever.
          if (std::ranges::count_if(m_clients, &Client::subscribed) >= 16) {
            reply["err"] = "too many subscribers";
          } else {
            client.subscribed = true;
            reply["ok"] = nullptr;
          }
        } else if (req.is_discarded()) {
          reply["err"] = "invalid JSON request";
        } else if (auto result = m_commands.dispatch(req)) {
          reply["ok"] = std::move(*result);
        } else {
          reply["err"] = std::move(result.error());
        }
      }
      client.readBuf.reset();
      client.writeBuf = reply.dump(-1, ' ', false, json::error_handler_t::replace);
      client.writeBuf.push_back('\n');
      client.writing = true;
      client.deadline = Clock::now() + kClientTimeout;
      return;
    }
  }

  void DesktopIpcServer::handleClientWrite(Client& client, bool& closeClient) {
    while (client.writeOffset < client.writeBuf.size()) {
      const auto n = ::send(
          client.fd, client.writeBuf.data() + client.writeOffset, client.writeBuf.size() - client.writeOffset,
          MSG_NOSIGNAL
      );
      if (n < 0) {
        if (errno == EINTR) {
          continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          return;
        }
        closeClient = true;
        return;
      }
      if (n == 0) {
        closeClient = true;
        return;
      }
      client.writeOffset += static_cast<std::size_t>(n);
    }
    if (client.subscribed) {
      client.writing = false;
      client.deadline = Clock::time_point::max();
    } else {
      closeClient = true;
    }
  }

  void DesktopIpcServer::dispatchPoll(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (m_fd < 0 || startIdx >= fds.size()) {
      return;
    }
    const auto now = Clock::now();
    const std::size_t existingCount = m_clients.size();
    for (std::size_t i = 0; i < existingCount; ++i) {
      const std::size_t fdIdx = startIdx + 1 + i;
      auto& client = m_clients[i];
      bool closeClient = now >= client.deadline;
      if (!closeClient && fdIdx < fds.size() && fds[fdIdx].fd == client.fd) {
        const short revents = fds[fdIdx].revents;
        if ((revents & (POLLERR | POLLNVAL)) != 0) {
          closeClient = true;
        } else if (client.subscribed && (revents & (POLLIN | POLLHUP)) != 0) {
          closeClient = true;
        } else if (!client.writing && (revents & (POLLIN | POLLHUP)) != 0) {
          handleClientRead(client, closeClient);
          if (!closeClient && client.writing) {
            handleClientWrite(client, closeClient);
          }
        } else if (client.writing && (revents & POLLOUT) != 0) {
          handleClientWrite(client, closeClient);
        }
      }
      if (closeClient) {
        ::close(client.fd);
        client.fd = -1;
      }
    }
    std::erase_if(m_clients, [](const Client& c) { return c.fd < 0; });

    if ((fds[startIdx].revents & POLLIN) != 0) {
      acceptPending();
    }
  }

} // namespace pollen::desktop
