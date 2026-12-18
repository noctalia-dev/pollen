#include "client.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <limits>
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

    using nlohmann::json;
    Reply
    query(std::string_view socket, const json& request, Deadline deadline, json::value_t type = json::value_t::object) {
      auto reply = exchange(socket, request.dump() + "\n", deadline);
      if (!reply) {
        return std::unexpected(reply.error());
      }
      auto message = json::parse(*reply, nullptr, false);
      if (auto error = message.find("err"); error != message.end() && error->is_string()) {
        return std::unexpected(error->get<std::string>());
      }
      auto ok = message.find("ok");
      if (ok == message.end() || ok->type() != type) {
        return std::unexpected("Invalid Umbriel reply");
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
        return std::unexpected("Invalid Umbriel config reply");
      }
      return reply;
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

  Reply windows(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "windows"}}, deadline, json::value_t::array);
  }

  Reply layers(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "layers"}}, deadline, json::value_t::array);
  }

  Reply outputs(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "outputs"}}, deadline, json::value_t::array);
  }

  Reply configGet(std::string_view socket, std::string_view key, Deadline deadline) {
    auto reply = query(socket, {{"cmd", "config-get"}, {"args", {key}}}, deadline);
    if (!reply) {
      if (reply.error() == "unknown config key: " + std::string(key)) {
        return json(nullptr);
      }
      return reply;
    }
    if (!reply->contains("value")) {
      return std::unexpected("Invalid Umbriel config reply");
    }
    return std::move(reply->at("value"));
  }

  std::expected<OutputPreview, std::string>
  previewOutputs(std::string_view socket, const json& set, const json& unset, Deadline deadline) {
    auto reply = query(socket, {{"cmd", "output-preview"}, {"set", set}, {"unset", unset}}, deadline);
    if (!reply) {
      return std::unexpected(reply.error());
    }
    const auto id = reply->find("id"), timeout = reply->find("timeout_ms");
    if (id == reply->end()
        || !id->is_number_unsigned()
        || *id == 0
        || timeout == reply->end()
        || !timeout->is_number_unsigned()
        || *timeout == 0
        || *timeout > std::numeric_limits<int>::max()) {
      return std::unexpected("Invalid Umbriel output preview");
    }
    return OutputPreview{id->get<std::uint64_t>(), std::chrono::milliseconds(timeout->get<int>())};
  }

  Reply confirmOutputs(std::string_view socket, std::uint64_t id, Deadline deadline) {
    return query(socket, {{"cmd", "output-confirm"}, {"id", id}}, deadline, json::value_t::null);
  }

  Reply revertOutputs(std::string_view socket, std::uint64_t id, Deadline deadline) {
    return query(socket, {{"cmd", "output-revert"}, {"id", id}}, deadline, json::value_t::null);
  }

  Reply configDump(std::string_view socket, Deadline deadline) {
    auto reply = configLayers(socket, {{"cmd", "config-dump"}}, deadline);
    if (!reply) {
      return reply;
    }
    const auto path = reply->find("overrides_path");
    if (path == reply->end()
        || (!path->is_null() && (!path->is_string() || path->get_ref<const std::string&>().empty()))
        || !reply->contains("base")
        || !reply->at("base").is_object()
        || !reply->contains("runtime_overrides")
        || !reply->at("runtime_overrides").is_object()) {
      return std::unexpected("Invalid Umbriel configuration layers");
    }
    return reply;
  }

  Reply configOverrides(std::string_view socket, const json& set, const json& unset, Deadline deadline) {
    return configLayers(socket, {{"cmd", "config-overrides"}, {"set", set}, {"unset", unset}}, deadline);
  }
} // namespace pollen::umbriel::ipc
