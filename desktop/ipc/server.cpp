#include "ipc/server.h"

#include <array>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace pollen::desktop {
  namespace {

    using nlohmann::json;
    constexpr std::size_t kMaxRequestBytes = 64 * 1024;
    constexpr int kConnectionTimeoutMs = 1000;

    std::string readLine(int clientFd) {
      std::string out;
      std::array<char, 4096> buf;
      pollfd pfd{clientFd, POLLIN, 0};
      while (out.size() < kMaxRequestBytes) {
        const int ready = poll(&pfd, 1, kConnectionTimeoutMs);
        if (ready <= 0) {
          break;
        }
        const auto n = recv(clientFd, buf.data(), buf.size(), 0);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
          continue;
        }
        if (n <= 0) {
          break;
        }
        const std::string_view part(buf.data(), static_cast<std::size_t>(n));
        const auto nl = part.find('\n');
        out.append(part.substr(0, nl));
        if (nl != part.npos) {
          return out;
        }
      }
      return out;
    }

    void writeAll(int clientFd, std::string_view data) {
      while (!data.empty()) {
        const auto n = send(clientFd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) {
          continue;
        }
        if (n <= 0) {
          return;
        }
        data.remove_prefix(static_cast<std::size_t>(n));
      }
    }

  } // namespace

  DesktopIpcServer::DesktopIpcServer(
      std::string socketPath, ConfigBackend config, ListProvider palettes, ListProvider templates
  )
      : m_socketPath(std::move(socketPath)), m_config(std::move(config)), m_palettes(std::move(palettes)),
        m_templates(std::move(templates)) {}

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
    ::unlink(m_socketPath.c_str());

    m_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (m_fd < 0) {
      return std::unexpected("failed to create IPC socket");
    }
    std::memcpy(addr.sun_path, m_socketPath.data(), m_socketPath.size());
    if (::bind(m_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
      const int err = errno;
      stop();
      return std::unexpected(std::string("failed to bind IPC socket: ") + std::strerror(err));
    }
    if (::listen(m_fd, 16) < 0) {
      const int err = errno;
      stop();
      return std::unexpected(std::string("failed to listen on IPC socket: ") + std::strerror(err));
    }
    return {};
  }

  void DesktopIpcServer::stop() {
    if (m_fd >= 0) {
      ::close(m_fd);
      m_fd = -1;
      ::unlink(m_socketPath.c_str());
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
    return {{"err", "unknown command: " + cmd}};
  }

  bool DesktopIpcServer::acceptOnce() {
    if (m_fd < 0) {
      return false;
    }
    const int clientFd = ::accept4(m_fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (clientFd < 0) {
      return false;
    }
    const auto line = readLine(clientFd);
    const auto req = json::parse(line, nullptr, false);
    const auto reply = req.is_discarded() ? json{{"err", "invalid JSON request"}} : dispatch(req);
    writeAll(clientFd, reply.dump() + "\n");
    ::close(clientFd);
    return true;
  }

} // namespace pollen::desktop
