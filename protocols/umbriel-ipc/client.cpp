#include "client.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace pollen::umbriel::ipc {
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

    std::expected<std::string, std::string>
    exchange(std::string_view path, std::string_view request, Clock::time_point deadline) {
      sockaddr_un address{.sun_family = AF_UNIX};
      if (path.empty() || path.size() >= sizeof(address.sun_path)) {
        return std::unexpected("Invalid Umbriel socket path");
      }
      std::memcpy(address.sun_path, path.data(), path.size());
      Socket stream;
      if (stream.fd < 0 || connect(stream.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        return std::unexpected("Cannot connect to Umbriel");
      }
      while (!request.empty()) {
        if (!ready(stream.fd, POLLOUT, deadline)) {
          return std::unexpected("Umbriel socket is not writable");
        }
        const auto count = send(stream.fd, request.data(), request.size(), MSG_NOSIGNAL);
        if (count < 0 && (errno == EINTR || errno == EAGAIN)) {
          continue;
        }
        if (count <= 0) {
          return std::unexpected("Failed to send Umbriel request");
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
      return std::unexpected("Incomplete or oversized Umbriel reply");
    }
  } // namespace

  std::string socketPath() {
    if (const char* path = std::getenv("UMBRIEL_SOCKET"); path && *path) {
      return path;
    }
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const char* display = std::getenv("WAYLAND_DISPLAY");
    if (!runtime || !*runtime || !display || !*display) {
      return {};
    }
    const auto path = std::string(runtime) + "/umbriel-" + display + ".sock";
    struct stat info{};
    return stat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode) ? path : std::string{};
  }

  std::expected<nlohmann::json, std::string>
  configGet(std::string_view socket, std::string_view key, Clock::time_point deadline) {
    using nlohmann::json;
    const json request = {{"cmd", "config-get"}, {"args", {key}}};
    auto reply = exchange(socket, request.dump() + "\n", deadline);
    if (!reply) {
      return std::unexpected(reply.error());
    }
    auto message = json::parse(*reply, nullptr, false);
    if (auto error = message.find("err"); error != message.end() && error->is_string()) {
      if (*error == "unknown config key: " + std::string(key)) {
        return json(nullptr);
      }
      return std::unexpected(error->get<std::string>());
    }
    auto result = message.find("ok");
    if (result == message.end() || !result->contains("value")) {
      return std::unexpected("Invalid Umbriel config reply");
    }
    return std::move(result->at("value"));
  }
} // namespace pollen::umbriel::ipc
