#include "client.h"

#include "audio_json.h"
#include "bluetooth_json.h"
#include "calendar.h"
#include "commands.h"
#include "community_palettes_json.h"
#include "community_plugins_json.h"
#include "community_templates_json.h"
#include "config_keys.h"
#include "gtk_json.h"
#include "ipc/exchange.h"
#include "network_json.h"
#include "plugin_id.h"
#include "qt_json.h"
#include "request.h"

#include <array>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <spanstream>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <unordered_set>

namespace pollen::desktop::ipc {
  namespace {
    using nlohmann::json;
    namespace wire = pollen::desktop::ipc::calendar;

    // Serialize in place: growing a string can leave earlier copies of a password in freed allocations.
    struct RequestFrame {
      std::array<char, kMaxRequestBytes + 1> bytes;
      std::ospanstream output{bytes};
      ~RequestFrame() { ::explicit_bzero(bytes.data(), output.span().size()); }
    };

    Reply query(
        std::string_view socket, const json& request, Deadline deadline,
        std::optional<json::value_t> type = json::value_t::object, bool requireSameUser = false
    ) {
      RequestFrame frame;
      try {
        frame.output << request << '\n';
      } catch (const json::type_error&) {
        return std::unexpected("Request contains invalid UTF-8");
      }
      if (!frame.output) {
        return std::unexpected("request too large");
      }
      const std::string_view payload(frame.bytes.data(), frame.output.span().size());
      auto reply = pollen::ipc::exchange("pollen-desktop", socket, payload, deadline, requireSameUser);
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

    template <class T>
    std::expected<T, std::string>
    queryObject(std::string_view socket, const json& request, Deadline deadline, const char* invalid) {
      auto reply = query(socket, request, deadline, json::value_t::object, true);
      if (!reply) {
        return std::unexpected(reply.error());
      }
      try {
        return reply->get<T>();
      } catch (const json::exception&) {
        return std::unexpected(invalid);
      }
    }

    Reply configLayers(std::string_view socket, const json& request, Deadline deadline) {
      auto reply = query(socket, request, deadline);
      if (reply
          && (!reply->contains(configKey::overrides)
              || !reply->at(configKey::overrides).is_object()
              || !reply->contains(configKey::effective)
              || !reply->at(configKey::effective).is_object())) {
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

  Reply identifyDisplays(std::string_view socket, std::span<const std::string> connectors, Deadline deadline) {
    return query(
        socket, {{"cmd", cmd::identifyDisplays}, {displayConnectors, connectors}}, deadline, json::value_t::boolean,
        true
    );
  }

  std::expected<RecordingInputs, std::string> recordingInputs(std::string_view socket, Deadline deadline) {
    return queryObject<RecordingInputs>(socket, {{"cmd", cmd::recordingInputs}}, deadline, "Invalid recording inputs");
  }

  std::expected<NotificationSenders, std::string> notificationSenders(std::string_view socket, Deadline deadline) {
    return queryObject<NotificationSenders>(
        socket, {{"cmd", cmd::notificationSenders}}, deadline, "Invalid notification senders"
    );
  }

  std::expected<audio::Status, std::string> audioStatus(std::string_view socket, Deadline deadline) {
    return queryObject<audio::Status>(socket, {{"cmd", cmd::audioStatus}}, deadline, "Invalid audio status");
  }

  Reply audioAction(std::string_view socket, const audio::Action& action, Deadline deadline) {
    json request = std::visit([](const auto& value) -> json { return value; }, action);
    request["cmd"] = cmd::audioAction;
    return query(socket, request, deadline, json::value_t::boolean, true);
  }

  std::expected<bluetooth::Status, std::string> bluetoothStatus(std::string_view socket, Deadline deadline) {
    return queryObject<bluetooth::Status>(
        socket, {{"cmd", cmd::bluetoothStatus}}, deadline, "Invalid Bluetooth status"
    );
  }

  Reply bluetoothAction(std::string_view socket, const bluetooth::Request& action, Deadline deadline) {
    json request = action;
    request["cmd"] = cmd::bluetoothAction;
    return query(socket, request, deadline, json::value_t::boolean, true);
  }

  std::expected<network::Status, std::string> networkStatus(std::string_view socket, Deadline deadline) {
    return queryObject<network::Status>(socket, {{"cmd", cmd::networkStatus}}, deadline, network::invalidStatus);
  }

  Reply networkSave(std::string_view socket, const network::Edit& edit, Deadline deadline) {
    json request = edit;
    request["cmd"] = cmd::networkSave;
    return query(socket, request, deadline, json::value_t::object, true);
  }

  Reply defaultTerminal(std::string_view socket, Deadline deadline, std::optional<std::string_view> id) {
    json request{{"cmd", cmd::defaultTerminal}};
    if (id) {
      request["id"] = *id;
    }
    return query(socket, request, deadline, json::value_t::string);
  }

  Reply calendarAccounts(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::calendarAccounts}}, deadline, json::value_t::object, true);
  }

  Reply calendarSave(std::string_view socket, json request, Deadline deadline) {
    PasswordGuard wipe{request};
    if (!request.is_object()) {
      return std::unexpected(wire::invalidField);
    }
    request["cmd"] = cmd::calendarSave;
    return query(socket, request, deadline, json::value_t::object, true);
  }

  Reply calendarRemove(std::string_view socket, std::string_view id, std::string_view revision, Deadline deadline) {
    return query(
        socket, {{"cmd", cmd::calendarRemove}, {wire::id, id}, {wire::revision, revision}}, deadline,
        json::value_t::object, true
    );
  }

  Reply calendarRefresh(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::calendarRefresh}}, deadline, json::value_t::object, true);
  }

  Reply configDump(std::string_view socket, Deadline deadline) {
    auto reply = configLayers(socket, {{"cmd", cmd::configDump}}, deadline);
    if (reply
        && (!reply->contains(configKey::base)
            || !reply->at(configKey::base).is_object()
            || !reply->contains(configKey::overridesPath)
            || !reply->at(configKey::overridesPath).is_string())) {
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
    if (reply && (!reply->contains(configKey::effective) || !reply->at(configKey::effective).is_object())) {
      return std::unexpected("Invalid pollen-desktop config-reload reply");
    }
    return reply;
  }

  Reply iconTheme(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::iconTheme}}, deadline, json::value_t::string);
  }

  Reply themePalette(std::string_view socket, Deadline deadline) {
    return query(socket, {{"cmd", cmd::themePalette}}, deadline, json::value_t::object, true);
  }

  void from_json(const json& data, LockAppearance& snapshot) {
    data.at(appearance::wallpapers).get_to(snapshot.wallpapers);
    data.at(appearance::defaultPath).get_to(snapshot.defaultPath);
    data.at(appearance::timeFormat).get_to(snapshot.timeFormat);
    data.at(appearance::dateFormat).get_to(snapshot.dateFormat);
    data.at(appearance::passwordStyle).get_to(snapshot.passwordStyle);
    snapshot.panel = {data.value(appearance::panelOpacity, 1.0F), data.value(appearance::panelBlur, true)};
    snapshot.cornerRadiusScale = data.value(appearance::cornerRadiusScale, 1.0F);
  }

  std::expected<LockAppearance, std::string> lockAppearance(std::string_view socket, Deadline deadline) {
    constexpr auto invalid = "Invalid lock appearance";
    auto reply = queryObject<LockAppearance>(socket, {{"cmd", cmd::lockAppearance}}, deadline, invalid);
    if (reply) {
      if ((reply->passwordStyle != appearance::defaultStyle && reply->passwordStyle != appearance::randomStyle)
          || !std::isfinite(reply->panel.opacity)
          || reply->panel.opacity < 0.0F
          || reply->panel.opacity > 1.0F
          || reply->cornerRadiusScale < 0.0F
          || reply->cornerRadiusScale > 2.0F
          || reply->timeFormat.contains('\0')
          || reply->dateFormat.contains('\0')
          || reply->defaultPath.contains('\0')) {
        return std::unexpected(invalid);
      }
      for (const auto& [connector, path] : reply->wallpapers) {
        if (connector.empty() || connector.contains('\0') || path.contains('\0')) {
          return std::unexpected(invalid);
        }
      }
    }
    return reply;
  }

  std::expected<community::Catalog, std::string> communityPalettes(std::string_view socket, Deadline deadline) {
    return queryObject<community::Catalog>(
        socket, {{"cmd", cmd::communityPalettes}}, deadline, "Invalid community palettes"
    );
  }

  std::expected<community::Catalog, std::string> customPalettes(std::string_view socket, Deadline deadline) {
    return queryObject<community::Catalog>(socket, {{"cmd", cmd::customPalettes}}, deadline, "Invalid custom palettes");
  }

  std::expected<community::TemplateCatalog, std::string>
  communityTemplates(std::string_view socket, Deadline deadline, bool refresh) {
    return queryObject<community::TemplateCatalog>(
        socket, {{"cmd", cmd::communityTemplates}, {community::kRefreshCatalog, refresh}}, deadline,
        "Invalid community templates"
    );
  }

  std::expected<community::TemplateReview, std::string>
  communityTemplate(std::string_view socket, std::string_view id, Deadline deadline) {
    return queryObject<community::TemplateReview>(
        socket, {{"cmd", cmd::communityTemplate}, {community::kTemplateId, id}}, deadline, "Invalid community template"
    );
  }

  std::expected<community::PluginCatalog, std::string>
  pluginCatalog(std::string_view socket, Deadline deadline, std::optional<bool> refresh) {
    json request{{"cmd", cmd::pluginCatalog}};
    if (refresh) {
      request[community::kRefreshCatalog] = *refresh;
    }
    constexpr auto invalid = "Invalid plugin catalog";
    auto result = queryObject<community::PluginCatalog>(socket, request, deadline, invalid);
    if (result) {
      if ((result->state == community::State::Ready || result->state == community::State::Offline)
          && result->catalogId.empty()) {
        return std::unexpected(invalid);
      }
      std::unordered_set<std::string_view> ids;
      for (const auto& plugin : result->plugins) {
        if (!isValidPluginId(plugin.id) || plugin.name.empty() || !ids.insert(plugin.id).second) {
          return std::unexpected(invalid);
        }
      }
    }
    return result;
  }

  Reply pluginChange(std::string_view socket, const community::PluginChange& change, Deadline deadline) {
    json request = change;
    request["cmd"] = cmd::pluginChange;
    return query(socket, request, deadline, json::value_t::boolean, true);
  }

  std::expected<community::SourceReview, std::string> pluginSourcePreview(
      std::string_view socket, std::string_view action, const community::PluginSource& source,
      std::string_view reviewId, Deadline deadline
  ) {
    constexpr auto invalid = "Invalid plugin source review";
    auto result = queryObject<community::SourceReview>(
        socket,
        {{"cmd", cmd::pluginSourcePreview},
         {community::kSourceAction, action},
         {community::kSourceRecord, source},
         {community::kSourceReviewId, reviewId}},
        deadline, invalid
    );
    if (result
        && result->state != community::State::Failed
        && (result->reviewId.empty() || (!reviewId.empty() && result->reviewId != reviewId))) {
      return std::unexpected(invalid);
    }
    return result;
  }

  Reply pluginSourceCommit(std::string_view socket, std::string_view reviewId, Deadline deadline) {
    return query(
        socket, {{"cmd", cmd::pluginSourceCommit}, {community::kSourceReviewId, reviewId}}, deadline,
        json::value_t::boolean, true
    );
  }

  Reply syncPointer(std::string_view socket, gtk::PointerChanges changes, Deadline deadline) {
    json request = changes;
    request["cmd"] = cmd::syncPointer;
    return query(socket, request, deadline, json::value_t::null);
  }

  std::expected<gtk::Catalog, std::string> gtkThemes(std::string_view socket, Deadline deadline) {
    return queryObject<gtk::Catalog>(socket, {{"cmd", cmd::gtkThemes}}, deadline, "Invalid GTK theme catalog");
  }

  std::expected<qt::Catalog, std::string> qtColorSchemes(std::string_view socket, Deadline deadline) {
    return queryObject<qt::Catalog>(
        socket, {{"cmd", cmd::qtColorSchemes}}, deadline, "Invalid Qt color scheme catalog"
    );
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
  Subscription::~Subscription() { reset(); }

  void Subscription::reset() {
    if (m_fd >= 0) {
      close(m_fd);
      m_fd = -1;
    }
    m_ready = false;
    m_buffer.clear();
  }

  void Subscription::start(std::string_view path) {
    reset();
    sockaddr_un addr{.sun_family = AF_UNIX};
    if (path.empty() || path.size() >= sizeof(addr.sun_path)) {
      return;
    }
    std::memcpy(addr.sun_path, path.data(), path.size());
    m_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    constexpr std::string_view request = "{\"cmd\":\"subscribe\"}\n";
    if (m_fd < 0
        || connect(m_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0
        || send(m_fd, request.data(), request.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(request.size())) {
      reset();
    }
  }

  Subscription::Changes Subscription::drain() {
    Changes changes;
    char buf[4096];
    for (;;) {
      const auto n = recv(m_fd, buf, sizeof(buf), 0);
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        break;
      }
      if (n <= 0 || m_buffer.size() + static_cast<std::size_t>(n) > 65536) {
        reset();
        break;
      }
      m_buffer.append(buf, static_cast<std::size_t>(n));
      std::size_t offset = 0;
      for (;;) {
        const auto end = m_buffer.find('\n', offset);
        if (end == std::string::npos) {
          break;
        }
        auto frame = json::parse(std::string_view(m_buffer).substr(offset, end - offset), nullptr, false);
        offset = end + 1;
        if (!frame.is_object() || (!m_ready && !frame.contains("ok"))) {
          reset();
          return changes;
        }
        if (!m_ready) {
          m_ready = true;
          changes.config = true;
        } else if (frame["event"] == "config-changed") {
          changes.config = true;
        } else if (frame["event"] == "palette-changed" && frame["palette"].is_object()) {
          changes.palette = std::move(frame["palette"]);
        }
      }
      m_buffer.erase(0, offset);
    }
    return changes;
  }
} // namespace pollen::desktop::ipc
