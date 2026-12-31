#include "client.h"

#include "ipc/exchange.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace pollen::umbriel::ipc {
  namespace {
    using nlohmann::json;
    Reply
    query(std::string_view socket, const json& request, Deadline deadline, json::value_t type = json::value_t::object) {
      auto reply = pollen::ipc::exchange("Umbriel", socket, request.dump() + "\n", deadline, true);
      if (!reply) {
        return std::unexpected(reply.error());
      }
      auto message = json::parse(*reply, nullptr, false);
      if (auto error = message.find("err"); error != message.end() && error->is_string()) {
        return std::unexpected(error->get<std::string>());
      }
      auto ok = message.find("ok");
      if (message.size() != 1 || ok == message.end() || ok->type() != type) {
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

  int connectSocket() {
    const auto path = socketPath();
    sockaddr_un address{.sun_family = AF_UNIX};
    if (path.empty() || path.size() >= sizeof(address.sun_path)) {
      return -1;
    }
    std::memcpy(address.sun_path, path.data(), path.size());
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd >= 0
        && (::connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 || !pollen::ipc::sameUser(fd))) {
      ::close(fd);
      return -1;
    }
    return fd;
  }

  Reply action(std::string_view socket, json fields, Deadline deadline) {
    fields["cmd"] = "action";
    return query(socket, fields, deadline, json::value_t::null);
  }

  LockReply parseLockSnapshot(const json& data) {
    if (!data.is_object()
        || data.size() != 3
        || !data.contains("id")
        || !data["id"].is_number_unsigned()
        || !data.contains("state")
        || !data.contains("logind")) {
      return std::unexpected("Invalid Umbriel lock snapshot");
    }
    LockSnapshot snapshot{.id = data["id"].get<std::uint64_t>()};
    const auto& state = data["state"];
    if (state == "unlocked") {
      snapshot.state = LockState::Unlocked;
    } else if (snapshot.id != 0 && state == "pending") {
      snapshot.state = LockState::Pending;
    } else if (snapshot.id != 0 && state == "locked") {
      snapshot.state = LockState::Locked;
    } else {
      return std::unexpected("Invalid Umbriel lock state");
    }
    const auto& owner = data["logind"];
    if (owner == "umbriel") {
      snapshot.logind = HintOwner::Umbriel;
    } else if (owner == "desktop") {
      snapshot.logind = HintOwner::Desktop;
    } else if (owner == "none") {
      snapshot.logind = HintOwner::None;
    } else {
      return std::unexpected("Invalid Umbriel lock hint owner");
    }
    return snapshot;
  }

  LockReply lock(std::string_view socket, Deadline deadline) {
    auto reply = query(socket, {{"cmd", "lock"}}, deadline);
    if (!reply) {
      return std::unexpected(reply.error());
    }
    return parseLockSnapshot(*reply);
  }

  Reply
  xwaylandSettings(std::string_view socket, std::string_view font, std::string_view iconTheme, Deadline deadline) {
    return query(socket, {{"cmd", "xwayland-settings"}, {"args", {font, iconTheme}}}, deadline, json::value_t::null);
  }

  Reply activateWorkspace(std::string_view socket, std::string_view id, std::string_view output, Deadline deadline) {
    return query(socket, {{"cmd", "workspace-activate"}, {"args", {id, output}}}, deadline, json::value_t::null);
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

  Reply color(std::string_view socket, Deadline deadline) { return query(socket, {{"cmd", "color"}}, deadline); }

  Reply tearing(std::string_view socket, Deadline deadline) { return query(socket, {{"cmd", "tearing"}}, deadline); }

  Reply actions(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "actions"}}, deadline, json::value_t::array);
  }

  Reply globalShortcuts(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "global-shortcuts"}}, deadline, json::value_t::array);
  }

  Reply editGlobalShortcuts(std::string_view socket, const std::vector<std::string>& args, Deadline deadline) {
    return query(socket, {{"cmd", "global-shortcuts-edit"}, {"args", args}}, deadline, json::value_t::boolean);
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

  Reply configSchema(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", "config-schema"}}, deadline, json::value_t::array);
  }

  Reply configOverrides(std::string_view socket, const json& set, const json& unset, Deadline deadline) {
    return configLayers(socket, {{"cmd", "config-overrides"}, {"set", set}, {"unset", unset}}, deadline);
  }
} // namespace pollen::umbriel::ipc
