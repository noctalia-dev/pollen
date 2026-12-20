#include "client.h"

#include "commands.h"
#include "ipc/exchange.h"

#include <cstdlib>
#include <optional>
#include <sys/stat.h>

namespace pollen::desktop::ipc {
  namespace {
    using nlohmann::json;
    Reply query(
        std::string_view socket, const json& request, Deadline deadline,
        std::optional<json::value_t> type = json::value_t::object
    ) {
      std::string frame;
      try {
        frame = request.dump();
      } catch (const json::type_error&) {
        return std::unexpected("Request contains invalid UTF-8");
      }
      frame.push_back('\n');
      auto reply = pollen::ipc::exchange("pollen-desktop", socket, frame, deadline);
      if (!reply) {
        return std::unexpected(reply.error());
      }
      auto message = json::parse(*reply, nullptr, false);
      if (!message.is_object() || message.size() != 1) {
        return std::unexpected("Invalid pollen-desktop reply");
      }
      if (auto error = message.find("err"); error != message.end() && error->is_string()) {
        return std::unexpected(error->get<std::string>());
      }
      auto ok = message.find("ok");
      if (ok == message.end() || (type && ok->type() != *type)) {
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
    return std::string(runtime) + "/pollen-desktop-" + std::string(wayland) + ".sock";
  }

  std::string availableSocketPath() {
    const auto path = socketPath();
    struct stat info{};
    return stat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode) ? path : std::string{};
  }

  Reply configDump(std::string_view socket, Deadline deadline) {
    auto reply = configLayers(socket, {{"cmd", cmd::configDump}}, deadline);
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
    json req = {{"cmd", cmd::configOverrides}};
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
    auto reply = query(socket, {{"cmd", cmd::configReload}}, deadline);
    if (reply && (!reply->contains("effective") || !reply->at("effective").is_object())) {
      return std::unexpected("Invalid pollen-desktop config-reload reply");
    }
    return reply;
  }

  Reply palettes(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::palettes}}, deadline, json::value_t::array);
  }

  Reply templates(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::templates}}, deadline, json::value_t::array);
  }

  Reply command(
      std::string_view socket, std::string_view name, std::span<const std::string_view> args, std::string_view cwd,
      Deadline deadline
  ) {
    json req{{"cmd", name}, {"args", args}};
    if (!cwd.empty()) {
      req["cwd"] = cwd;
    }
    return query(socket, req, deadline, std::nullopt);
  }
} // namespace pollen::desktop::ipc
