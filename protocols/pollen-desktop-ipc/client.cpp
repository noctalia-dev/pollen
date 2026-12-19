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

namespace pollen::desktop::ipc {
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
        return std::unexpected("Invalid pollen-desktop socket path");
      }
      std::memcpy(address.sun_path, path.data(), path.size());
      Socket stream;
      if (stream.fd < 0 || connect(stream.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        return std::unexpected("Cannot connect to pollen-desktop");
      }
      while (!request.empty()) {
        if (!ready(stream.fd, POLLOUT, deadline)) {
          return std::unexpected("pollen-desktop socket is not writable");
        }
        const auto count = send(stream.fd, request.data(), request.size(), MSG_NOSIGNAL);
        if (count < 0 && (errno == EINTR || errno == EAGAIN)) {
          continue;
        }
        if (count <= 0) {
          return std::unexpected("Failed to send pollen-desktop request");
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
      return std::unexpected("Incomplete or oversized pollen-desktop reply");
    }

    using nlohmann::json;
    Reply
    query(std::string_view socket, const json& request, Deadline deadline, json::value_t type = json::value_t::object) {
      auto reply = exchange(socket, request.dump() + "\n", deadline);
      if (!reply) {
        return std::unexpected(reply.error());
      }
      auto message = json::parse(*reply, nullptr, false);
      if (message.is_discarded() || !message.is_object()) {
        return std::unexpected("Invalid pollen-desktop reply");
      }
      if (auto error = message.find("err"); error != message.end() && error->is_string()) {
        return std::unexpected(error->get<std::string>());
      }
      auto ok = message.find("ok");
      if (ok == message.end() || ok->type() != type) {
        return std::unexpected("Invalid pollen-desktop reply");
      }
      return std::move(*ok);
    }

    Reply configLayers(std::string_view socket, const json& request, Deadline deadline) {
      auto reply = query(socket, request, deadline);
      if (reply
          && (!reply->contains("overrides")
              || !reply->at("overrides").is_object()
              || !reply->contains("effective")
              || !reply->at("effective").is_object())) {
        return std::unexpected("Invalid pollen-desktop config reply");
      }
      return reply;
    }
  } // namespace

  std::string socketPath() {
    if (const char* path = std::getenv("POLLEN_DESKTOP_SOCKET"); path && *path) {
      return path;
    }
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) {
      return {};
    }
    const char* display = std::getenv("WAYLAND_DISPLAY");
    const std::string_view wayland = (display && *display) ? display : "wayland-0";
    const auto path = std::string(runtime) + "/pollen-desktop-" + std::string(wayland) + ".sock";
    struct stat info{};
    return stat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode) ? path : std::string{};
  }

  Reply configDump(std::string_view socket, Deadline deadline) {
    auto reply = configLayers(socket, {{"cmd", "config-dump"}}, deadline);
    if (reply
        && (!reply->contains("base")
            || !reply->at("base").is_object()
            || !reply->contains("overrides_path")
            || !reply->at("overrides_path").is_string())) {
      return std::unexpected("Invalid pollen-desktop config-dump reply");
    }
    return reply;
  }

  Reply configOverrides(std::string_view socket, const json& set, const json& unset, bool unsetAll, Deadline deadline) {
    json req = {{"cmd", "config-overrides"}};
    if (!set.is_null() && !set.empty()) {
      req["set"] = set;
    }
    if (!unset.is_null() && !unset.empty()) {
      req["unset"] = unset;
    }
    if (unsetAll) {
      req["unset_all"] = true;
    }
    return configLayers(socket, req, deadline);
  }

  Reply configReload(std::string_view socket, Deadline deadline) {
    auto reply = query(socket, {{"cmd", "config-reload"}}, deadline);
    if (reply && (!reply->contains("effective") || !reply->at("effective").is_object())) {
      return std::unexpected("Invalid pollen-desktop config-reload reply");
    }
    return reply;
  }

  Reply palettes(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "palettes"}}, deadline, json::value_t::array);
  }

  Reply templates(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "templates"}}, deadline, json::value_t::array);
  }

  Reply action(std::string_view socket, std::string_view command, std::string_view cwd, Deadline deadline) {
    json req{{"cmd", "action"}, {"command", command}};
    if (!cwd.empty()) {
      req["cwd"] = cwd;
    }
    return query(socket, req, deadline);
  }
} // namespace pollen::desktop::ipc
