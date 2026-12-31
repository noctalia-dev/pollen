#pragma once

#include "backends/config_document.h"
#include "desktop_schema.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/community_templates_json.h"
#include "pollen-desktop-ipc/settings_schema.h"
#include "test_check.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace pollen {
  using nlohmann::json;
  namespace ipc = desktop::ipc;
  namespace community = ipc::community;

  enum class TemplateReply { Ready, Offline, Malformed };

  struct MockDesktopServer {
    std::filesystem::path dir;
    std::string socketPath;
    int listenFd = -1;
    std::atomic<bool> stop{false};
    std::atomic<bool> rejectWrites{false};
    std::atomic<bool> rejectTemplates{false};
    std::atomic<int> writes{0};
    std::atomic<TemplateReply> templateReply{TemplateReply::Ready};
    json homeControls, pluginTypes;
    json widgetTypes = json::parse(R"([
      {"type":"screen_recorder","fields":[{"key":"show_tooltip","control":"bool","default":true,"inherits_from_bar":true}]},
      {"type":"clock","fields":[{"key":"format","control":"string","default":"%H:%M"}]},
      {"type":"dock","fields":[
        {"key":"pinned","control":"string_list","default":[]},
        {"key":"magnification_scale","control":"double","default":1.45,"min":1,"max":2,"step":0.05},
        {"key":"appearance","control":"select","default":"auto","options":[{"value":"auto"}]}]}
    ])");
    std::thread worker;
    // Intentionally differ from catalog defaults (pure_black_dark=false, enable_builtin_templates=true).
    json base{
        {"theme",
         {{"mode", "auto"},
          {"source", "wallpaper"},
          {"shell_mode", "follow"},
          {"wallpaper_scheme", "m3-rainbow"},
          {"builtin", "Pollen"},
          {"pure_black_dark", true},
          {"templates",
           {{"enable_builtin_templates", false},
            {"community_ids", {"tern", "unknown_app"}},
            {"reload_approvals", {R"(tern:{"colors":{"command":["tern","reload"]}})"}}}}}},
        {"wallpaper",
         {{"enabled", true},
          {"fill_mode", "fit"},
          {"automation", {{"order", "alphabetical"}}},
          {"transition_duration", 1500}}},
        {"notification", {{"max_visible", 9.6}, {"history_retention_hours", 9999.0}, {"scale", 1.5}}},
        {"audio", {{"sound_theme", "freedesktop"}}},
        {"desktop_icons",
         {{"enabled", false}, {"size", "medium"}, {"output", ""}, {"insert_hint", false}, {"locked", false}}},
        {"desktop_widgets", {{"enabled", false}}},
        {"shell",
         {{"corner_radius_scale", 1.25},
          {"font", {{"family", "Inter"}, {"size", 16}}},
          {"panel", {{"control_center_placement", "floating"}}},
          {"launcher", {{"search_position", "top"}, {"auto_paste", "ctrl_v"}}},
          {"screenshot", {{"format", "webp"}, {"confirm_region", true}, {"region_modifier", "space"}}}}},
        {"calendar", {{"reminders", {{"default_lead_minutes", 95}}}}}
    };
    json overrides = json::object();

    MockDesktopServer() {
      std::string tmpl = (std::filesystem::temp_directory_path() / "pollen-ds-XXXXXX").string();
      char* created = ::mkdtemp(tmpl.data());
      TEST_CHECK(created != nullptr);
      dir = created;
      socketPath = (dir / "pollen-desktop.sock").string();

      listenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
      TEST_CHECK(listenFd >= 0);
      sockaddr_un addr{.sun_family = AF_UNIX};
      TEST_CHECK(socketPath.size() < sizeof(addr.sun_path));
      std::memcpy(addr.sun_path, socketPath.data(), socketPath.size());
      TEST_CHECK(::bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
      TEST_CHECK(::listen(listenFd, 8) == 0);

      worker = std::thread([this] { run(); });
    }

    ~MockDesktopServer() {
      stop.store(true);
      if (worker.joinable()) {
        worker.join();
      }
      if (listenFd >= 0) {
        ::close(listenFd);
      }
      std::error_code ec;
      std::filesystem::remove_all(dir, ec);
    }

    static void setDotted(json& root, std::string_view dotted, const json& value) {
      json* cur = &root;
      std::size_t pos = 0;
      while (true) {
        const auto dot = dotted.find('.', pos);
        const auto part = std::string(dotted.substr(pos, dot == std::string_view::npos ? dot : dot - pos));
        if (dot == std::string_view::npos) {
          (*cur)[part] = value;
          return;
        }
        if (!cur->contains(part) || !(*cur)[part].is_object()) {
          (*cur)[part] = json::object();
        }
        cur = &(*cur)[part];
        pos = dot + 1;
      }
    }

    static void eraseDotted(json& root, std::string_view dotted) {
      const auto dot = dotted.find('.');
      const auto part = std::string(dotted.substr(0, dot == std::string_view::npos ? dot : dot - 0));
      if (!root.is_object() || !root.contains(part)) {
        return;
      }
      if (dot == std::string_view::npos) {
        root.erase(part);
        return;
      }
      eraseDotted(root[part], dotted.substr(dot + 1));
      if (root[part].is_object() && root[part].empty()) {
        root.erase(part);
      }
    }

    static void mergeJson(json& dst, const json& src) {
      for (const auto& [k, v] : src.items()) {
        if (v.is_object() && dst.contains(k) && dst[k].is_object()) {
          mergeJson(dst[k], v);
        } else {
          dst[k] = v;
        }
      }
    }

    json effective() const {
      json out = base;
      mergeJson(out, overrides);
      // Desktop exports monitor values by match, not by the table key used in the file.
      if (out.contains("bar")) {
        for (auto& bar : out.at("bar")) {
          if (bar.contains("monitor")) {
            auto monitors = std::move(bar.at("monitor"));
            for (const auto& [key, table] : monitors.items()) {
              const auto match = table.value("match", key);
              bar["monitor"][match] = std::move(table);
            }
          }
        }
      }
      return out;
    }

    json layers() const {
      return {
          {"ok",
           {{"base", base},
            {"overrides", overrides},
            {"effective", effective()},
            {ipc::kBarBaseline, base},
            {"widget_actions",
             {{"gestures", {"left", "right", "middle", "scroll_up"}},
              {"commands",
               {{{"verb", "panel-toggle"},
                 {"label", "Toggle panel"},
                 {"description", "Toggle a panel"},
                 {"arguments", "<panel>"},
                 {"required", true}}}},
              {"types",
               {{"clock",
                 {{"defaults", {{"left", "panel-toggle calendar"}, {"middle", "settings-open-widget"}}},
                  {"reserved", {"right"}}}},
                {ipc::kEmptySpace,
                 {{"defaults", {{"right", "panel-toggle control-center home"}}}, {"reserved", json::array()}}}}},
              {"instances", {{"local", {{"scroll_up", "volume-up"}}}}},
              {"monitors", json::parse(R"({"work":{"DP-1":{"local":{"scroll_up":"volume-down"}}}})")}}},
            {"control_center_controls", homeControls},
            {"widget_types", widgetTypes},
            {"plugin_types", pluginTypes},
            {ipc::settings_schema::root, desktopSchema()},
            {"overrides_path", (dir / "pollen.toml").string()}}}
      };
    }

    json handle(const json& req) {
      const auto& cmd = req.at("cmd").get_ref<const std::string&>();
      if (cmd == "config-dump") {
        return layers();
      }
      if (cmd == "config-overrides") {
        if (rejectWrites) {
          return {{"err", "read only"}};
        }
        ++writes;
        if (req.contains("unset") && req["unset"].is_array()) {
          for (const auto& entry : req["unset"]) {
            eraseDotted(overrides, entry.get<std::string>());
          }
        }
        if (req.contains("set") && req["set"].is_object()) {
          for (const auto& [k, v] : req["set"].items()) {
            // The desktop drops an override that changes nothing.
            if (atPath(base, k) == v) {
              eraseDotted(overrides, k);
            } else {
              setDotted(overrides, k, v);
            }
          }
        }
        return {{"ok", {{"overrides", overrides}, {"effective", effective()}}}};
      }
      if (cmd == "community-templates") {
        if (templateReply == TemplateReply::Offline) {
          return {{"ok", community::TemplateCatalog{.state = community::State::Offline}}};
        }
        json catalog = community::TemplateCatalog{community::State::Ready, {{"test-app", "Terminal"}}};
        if (templateReply == TemplateReply::Malformed) {
          catalog["templates"][0]["category"] = 42;
        }
        return {{"ok", std::move(catalog)}};
      }
      if (cmd == "community-template") {
        if (req.value("id", "") != "test-app") {
          return {{"err", "unknown template"}};
        }
        if (templateReply == TemplateReply::Offline) {
          return {{"ok", community::TemplateReview{.state = community::State::Offline}}};
        }
        json review = community::TemplateReview{
            community::State::Ready,
            "Test App",
            {{"colors", {"dark.css", "light.css"}, "~/.config/test", R"({"process":"test-app","signal":"SIGUSR1"})"}},
            {"README.md", "template.toml"},
            R"(test-app:{"colors":{"process":"test-app","signal":"SIGUSR1"}})"
        };
        if (templateReply == TemplateReply::Malformed) {
          review["entries"][0].erase("reload");
        }
        return {{"ok", std::move(review)}};
      }
      if (cmd == "templates") {
        if (rejectTemplates) {
          return {{"err", "busy"}};
        }
        return {
            {"ok",
             json::array(
                 {{{"id", "gtk4"}, {"outputs", {"gtk.css", 42}}},
                  {{"id", "gtk4"}},
                  {{"id", 1}},
                  {{"id", "gtk3"}, {"name", "GTK 3"}}}
             )}
        };
      }
      if (cmd == "theme-palette") {
        return {{"ok", {{"light", true}, {"colors", {{"primary", "#112233ff"}}}}}};
      }
      return {{"err", "unknown cmd"}};
    }

    void run() {
      while (!stop.load()) {
        pollfd pfd{listenFd, POLLIN, 0};
        if (::poll(&pfd, 1, 20) <= 0 || (pfd.revents & POLLIN) == 0) {
          continue;
        }
        const int fd = ::accept4(listenFd, nullptr, nullptr, SOCK_CLOEXEC);
        if (fd < 0) {
          continue;
        }
        std::string buf;
        char chunk[4096];
        while (!buf.contains('\n')) {
          const auto n = ::read(fd, chunk, sizeof(chunk));
          if (n <= 0) {
            break;
          }
          buf.append(chunk, static_cast<std::size_t>(n));
        }
        if (const auto nl = buf.find('\n'); nl != std::string::npos) {
          const auto req = json::parse(buf.substr(0, nl));
          const auto reply = handle(req).dump() + "\n";
          (void)::write(fd, reply.data(), reply.size());
        }
        ::close(fd);
      }
    }
  };
} // namespace pollen
