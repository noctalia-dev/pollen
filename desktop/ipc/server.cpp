#include "ipc/server.h"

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
    constexpr std::size_t kMaxRequestBytes = 64 * 1024;
    constexpr std::size_t kMaxClients = 32;
    constexpr auto kClientTimeout = std::chrono::milliseconds(1000);

  } // namespace

  DesktopIpcServer::DesktopIpcServer(
      std::string socketPath, ConfigBackend config, ListProvider palettes, ListProvider templates, ActionHandler action
  )
      : m_socketPath(std::move(socketPath)), m_config(std::move(config)), m_palettes(std::move(palettes)),
        m_templates(std::move(templates)), m_action(std::move(action)) {}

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
      if (m_clients.size() >= kMaxClients) {
        ::close(clientFd);
        continue;
      }
      m_clients.push_back(Client{.fd = clientFd, .deadline = Clock::now() + kClientTimeout});
    }
  }

  void DesktopIpcServer::handleClientRead(Client& client, bool& closeClient) {
    std::array<char, 4096> buf;
    for (;;) {
      const auto n = ::recv(client.fd, buf.data(), buf.size(), 0);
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
      const std::string_view part(buf.data(), static_cast<std::size_t>(n));
      const auto nl = part.find('\n');
      const std::size_t take = (nl == part.npos) ? part.size() : nl;
      if (client.readBuf.size() + take > kMaxRequestBytes) {
        client.writeBuf = json{{"err", "request too large"}}.dump() + "\n";
        client.writing = true;
        client.deadline = Clock::now() + kClientTimeout;
        return;
      }
      client.readBuf.append(part.substr(0, take));
      if (nl != part.npos) {
        const auto req = json::parse(client.readBuf, nullptr, false);
        const auto reply = req.is_discarded() ? json{{"err", "invalid JSON request"}} : dispatch(req);
        client.writeBuf = reply.dump() + "\n";
        client.readBuf.clear();
        client.writing = true;
        client.deadline = Clock::now() + kClientTimeout;
        return;
      }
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
    closeClient = true;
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

  json DesktopIpcServer::dispatch(const json& request) {
    if (!request.is_object() || !request.contains("cmd") || !request["cmd"].is_string()) {
      return {{"err", "missing or invalid 'cmd'"}};
    }
    const auto& cmd = request["cmd"].get_ref<const std::string&>();
    if (cmd == "config-dump") {
      if (!m_config.dump) {
        return {{"err", "config-dump unavailable"}};
      }
      return {{"ok", m_config.dump()}};
    }
    if (cmd == "config-overrides") {
      if (!m_config.applyOverrides) {
        return {{"err", "config-overrides unavailable"}};
      }
      const json set = request.contains("set") ? request["set"] : json(nullptr);
      const json unset = request.contains("unset") ? request["unset"] : json(nullptr);
      const bool unsetAll =
          request.contains("unset_all") && request["unset_all"].is_boolean() && request["unset_all"].get<bool>();
      auto result = m_config.applyOverrides(set, unset, unsetAll);
      if (!result) {
        return {{"err", result.error()}};
      }
      return {{"ok", std::move(*result)}};
    }
    if (cmd == "config-reload") {
      if (!m_config.reload) {
        return {{"err", "config-reload unavailable"}};
      }
      auto result = m_config.reload();
      if (!result) {
        return {{"err", result.error()}};
      }
      return {{"ok", std::move(*result)}};
    }
    if (cmd == "palettes") {
      if (!m_palettes) {
        return {{"err", "palettes provider unavailable"}};
      }
      auto result = m_palettes();
      if (!result) {
        return {{"err", result.error()}};
      }
      return {{"ok", std::move(*result)}};
    }
    if (cmd == "templates") {
      if (!m_templates) {
        return {{"err", "templates provider unavailable"}};
      }
      auto result = m_templates();
      if (!result) {
        return {{"err", result.error()}};
      }
      return {{"ok", std::move(*result)}};
    }
    if (cmd == "action") {
      if (!m_action) {
        return {{"err", "action handler unavailable"}};
      }
      if (!request.contains("command") || !request["command"].is_string()) {
        return {{"err", "missing or invalid 'command'"}};
      }
      const auto& command = request["command"].get_ref<const std::string&>();
      const std::string cwd =
          (request.contains("cwd") && request["cwd"].is_string()) ? request["cwd"].get<std::string>() : std::string{};
      auto result = m_action(command, cwd);
      if (!result) {
        return {{"err", result.error()}};
      }
      return {{"ok", {{"output", std::move(*result)}}}};
    }
    return {{"err", "unknown command: " + cmd}};
  }

} // namespace pollen::desktop
