#include "backends/desktop/store.h"
#include "catalog/catalog.h"
#include "catalog/value_codec.h"
#include "model/model.h"
#include "test_check.h"

#include <algorithm>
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
#include <unordered_set>

using nlohmann::json;
using pollen::Model;
using pollen::setting;
using pollen::desktop::Store;

namespace {

  struct MockDesktopServer {
    std::filesystem::path dir;
    std::string socketPath;
    int listenFd = -1;
    std::atomic<bool> stop{false};
    std::atomic<bool> rejectWrites{false};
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
          {"templates", {{"enable_builtin_templates", false}}}}},
        {"wallpaper",
         {{"enabled", true},
          {"fill_mode", "fit"},
          {"automation", {{"order", "alphabetical"}}},
          {"transition_duration", 1500}}},
        {"notification", {{"width", 400}}},
        {"audio", {{"sound_theme", "freedesktop"}, {"spectrum_frame_rate", 120}}},
        {"desktop_widgets", {{"grid", {{"visible", false}, {"cell_size", 32}}}}},
        {"control_center",
         {{"width", 800},
          {"sidebar", "full"},
          {"show_shortcut_labels", false},
          {"show_session_button", false},
          {"show_avatar_border", false},
          {"calendar", {{"show_events_card", false}}}}},
        {"shell",
         {{"corner_radius_scale", 1.25},
          {"font_family", "Inter"},
          {"font_size", 16},
          {"launcher", {{"search_position", "top"}, {"auto_paste", "ctrl_v"}}},
          {"screenshot",
           {{"format", "webp"},
            {"confirm_region", true},
            {"region_modifier", "space"},
            {"region_border_width", 2.5},
            {"region_dim_opacity", 0.4},
            {"show_region_hint", false},
            {"show_region_dimensions", false},
            {"skip_annotate_on_copy_save", true}}}}},
        {"system",
         {{"monitor",
           {{"cpu_poll_seconds", 5.0},
            {"gpu_poll_seconds", 9.6},
            {"disk_poll_seconds", 999.0},
            {"cpu_usage_critical_threshold", 95}}}}}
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
      return out;
    }

    json layers() const {
      return {
          {"ok",
           {{"base", base},
            {"overrides", overrides},
            {"effective", effective()},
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
        if (req.contains("set") && req["set"].is_object()) {
          for (const auto& [k, v] : req["set"].items()) {
            setDotted(overrides, k, v);
          }
        }
        if (req.contains("unset") && req["unset"].is_array()) {
          for (const auto& entry : req["unset"]) {
            eraseDotted(overrides, entry.get<std::string>());
          }
        }
        return {{"ok", {{"overrides", overrides}, {"effective", effective()}}}};
      }
      if (cmd == "templates") {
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

} // namespace

int main() {
  MockDesktopServer server;
  Store store(server.socketPath);
  Model model;

  TEST_CHECK(std::get<std::string>(model.get("control_center.sidebar")) == "Hidden");
  TEST_CHECK(std::get<std::string>(model.get("control_center.sidebar_section")) == "Hidden");
  TEST_CHECK(std::get<bool>(model.get("control_center.show_shortcut_labels")));

  // 1. Load hydrates inherited base values that differ from catalog defaults.
  TEST_CHECK(store.load(model).has_value());
  TEST_CHECK(std::get<std::string>(model.get("theme.mode")) == "Automatic");
  TEST_CHECK(std::get<std::string>(model.get("theme.source")) == "From wallpaper");
  TEST_CHECK(std::get<std::string>(model.get("theme.shell_mode")) == "Follow apps");
  TEST_CHECK(std::get<bool>(model.get("theme.pure_black_dark")) == true);
  TEST_CHECK(std::get<bool>(model.get("theme.templates.enable_builtin_templates")) == false);
  TEST_CHECK(!model.isVisible(setting("theme.templates.builtin_ids")));
  TEST_CHECK(model.builtinTemplates.size() == 2);
  TEST_CHECK(model.builtinTemplates[0].name == "GTK 3");
  TEST_CHECK(
      model.builtinTemplates[1].name == "gtk4" && model.builtinTemplates[1].outputs == pollen::StringList{"gtk.css"}
  );
  TEST_CHECK(std::get<int>(model.get("shell.corner_radius_scale")) == 125);
  TEST_CHECK(std::get<int>(model.get("shell.font_size")) == 16);
  TEST_CHECK(store.palette().at("colors").at("primary") == "#112233ff");
  TEST_CHECK(std::get<std::string>(model.get("wallpaper.fill_mode")) == "Fit");
  TEST_CHECK(std::get<std::string>(model.get("wallpaper.automation.order")) == "Alphabetical");
  TEST_CHECK(std::get<int>(model.get("wallpaper.transition_duration")) == 1500);
  TEST_CHECK(std::get<int>(model.get("control_center.width")) == 800);
  TEST_CHECK(!std::get<bool>(model.get("control_center.calendar.show_events_card")));
  TEST_CHECK(std::get<int>(model.get("notification.width")) == 400);
  TEST_CHECK(std::get<std::string>(model.get("theme.wallpaper_scheme")) == "m3-rainbow");
  TEST_CHECK(std::get<std::string>(model.get("audio.sound_theme")) == "freedesktop");
  TEST_CHECK(std::get<std::string>(model.get("audio.spectrum_frame_rate")) == "120");
  TEST_CHECK(std::get<std::string>(model.get("shell.screenshot.format")) == "WebP");
  TEST_CHECK(std::get<bool>(model.get("shell.screenshot.confirm_region")));
  TEST_CHECK(std::get<bool>(model.get("shell.screenshot.skip_annotate_on_copy_save")));
  TEST_CHECK(std::get<std::string>(model.get("shell.screenshot.region_modifier")) == "space");
  TEST_CHECK(std::get<int>(model.get("shell.screenshot.region_border_width")) == 250);
  TEST_CHECK(std::get<int>(model.get("shell.screenshot.region_dim_opacity")) == 40);
  TEST_CHECK(!std::get<bool>(model.get("shell.screenshot.show_region_hint")));
  TEST_CHECK(!std::get<bool>(model.get("shell.screenshot.show_region_dimensions")));
  TEST_CHECK(std::get<std::string>(model.get("control_center.sidebar")) == "Icons and labels");
  TEST_CHECK(std::get<std::string>(model.get("shell.launcher.search_position")) == "Top");
  TEST_CHECK(std::get<std::string>(model.get("shell.launcher.auto_paste")) == "Ctrl+V");
  TEST_CHECK(!std::get<bool>(model.get("desktop_widgets.grid.visible")));
  TEST_CHECK(std::get<int>(model.get("desktop_widgets.grid.cell_size")) == 32);
  TEST_CHECK(std::get<int>(model.get("system.monitor.cpu_poll_seconds")) == 5);
  TEST_CHECK(std::get<int>(model.get("system.monitor.gpu_poll_seconds")) == 10);
  TEST_CHECK(std::get<int>(model.get("system.monitor.disk_poll_seconds")) == 120);
  TEST_CHECK(std::get<int>(model.get("system.monitor.cpu_usage_critical_threshold")) == 95);

  TEST_CHECK(!std::get<bool>(model.get("control_center.show_shortcut_labels")));
  TEST_CHECK(!std::get<bool>(model.get("control_center.show_session_button")));
  TEST_CHECK(!std::get<bool>(model.get("control_center.show_avatar_border")));
  TEST_CHECK(model.set(setting("control_center.show_shortcut_labels"), true));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["control_center"]["show_shortcut_labels"] == true);

  // 2. Setting pure_black_dark to false (the catalog default, NOT base!) must send `set`, not `unset`.
  TEST_CHECK(model.set(setting("theme.pure_black_dark"), false));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(model.changed(setting("theme.pure_black_dark")));
  TEST_CHECK(server.overrides["theme"]["pure_black_dark"] == false);

  TEST_CHECK(model.set(setting("shell.screenshot.region_modifier"), std::string("ctrl")));
  TEST_CHECK(model.set(setting("shell.screenshot.region_border_width"), 150));
  TEST_CHECK(model.set(setting("shell.screenshot.region_dim_opacity"), 75));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["shell"]["screenshot"]["region_modifier"] == "ctrl");
  TEST_CHECK(server.overrides["shell"]["screenshot"]["region_border_width"] == 1.5);
  TEST_CHECK(server.overrides["shell"]["screenshot"]["region_dim_opacity"] == 0.75);

  // Enum keys translate UI labels <-> wire values bidirectionally.
  TEST_CHECK(model.set(setting("theme.mode"), std::string("Light")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["theme"]["mode"] == "light");
  TEST_CHECK(model.set(setting("theme.source"), std::string("Built-in")));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["theme"]["source"] == "builtin");

  // Percent key scales 150 -> 1.5 over IPC.
  TEST_CHECK(model.set(setting("shell.corner_radius_scale"), 150));
  TEST_CHECK(store.save(model).has_value());
  TEST_CHECK(server.overrides["shell"]["corner_radius_scale"] == 1.5);

  // 3. Reopen into a fresh model/store sees the persisted overrides.
  Store reopenedStore(server.socketPath);
  Model reopened;
  TEST_CHECK(reopenedStore.load(reopened).has_value());
  TEST_CHECK(std::get<std::string>(reopened.get("theme.mode")) == "Light");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.source")) == "Built-in");
  TEST_CHECK(std::get<bool>(reopened.get("theme.pure_black_dark")) == false);
  TEST_CHECK(std::get<int>(reopened.get("shell.corner_radius_scale")) == 150);

  TEST_CHECK(std::get<std::string>(reopened.get("shell.screenshot.region_modifier")) == "ctrl");
  TEST_CHECK(std::get<int>(reopened.get("shell.screenshot.region_border_width")) == 150);
  TEST_CHECK(std::get<int>(reopened.get("shell.screenshot.region_dim_opacity")) == 75);
  TEST_CHECK(reopened.resetPage("screenshots") && reopenedStore.save(reopened));

  TEST_CHECK(std::get<bool>(reopened.get("control_center.show_shortcut_labels")));
  TEST_CHECK(reopened.resetPage("panels") && reopenedStore.save(reopened));
  TEST_CHECK(!std::get<bool>(reopened.get("control_center.show_shortcut_labels")));

  // 4. Reset page sends `unset` for appearance keys and hydrates back to inherited base (auto/wallpaper/true/125%).
  TEST_CHECK(reopened.resetPage("appearance") && reopenedStore.save(reopened));
  TEST_CHECK(server.overrides.empty());
  TEST_CHECK(std::get<std::string>(reopened.get("theme.mode")) == "Automatic");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.source")) == "From wallpaper");
  TEST_CHECK(std::get<std::string>(reopened.get("theme.shell_mode")) == "Follow apps");
  TEST_CHECK(std::get<bool>(reopened.get("theme.pure_black_dark")) == true);
  TEST_CHECK(std::get<bool>(reopened.get("theme.templates.enable_builtin_templates")) == false);
  TEST_CHECK(std::get<int>(reopened.get("shell.corner_radius_scale")) == 125);

  const auto& black = setting("theme.pure_black_dark");
  TEST_CHECK(!reopened.changed(black));
  TEST_CHECK(reopened.set(black, false) && reopenedStore.save(reopened));
  TEST_CHECK(reopened.set(black, true) && reopenedStore.save(reopened));
  TEST_CHECK(server.overrides.empty());

  const auto& high = setting("system.monitor.cpu_usage_critical_threshold");
  const auto& sensor = setting("system.monitor.cpu_temp_sensor_path");
  TEST_CHECK(reopened.set(high, 80) && reopened.set(sensor, std::string("/tmp/sensor")));
  server.rejectWrites = true;
  TEST_CHECK(!reopenedStore.save(reopened));
  TEST_CHECK(reopened.changed(high) && server.overrides.empty());
  server.rejectWrites = false;
  TEST_CHECK(reopenedStore.save(reopened));
  const auto& monitor = server.overrides.at("system").at("monitor");
  TEST_CHECK(monitor.at("cpu_usage_critical_threshold") == 80);
  TEST_CHECK(!monitor.contains("cpu_usage_activity_threshold"));
  TEST_CHECK(monitor.at("cpu_temp_sensor_path") == "/tmp/sensor");
  server.rejectWrites = true;
  TEST_CHECK(reopened.resetPage("monitor") && !reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(high) == pollen::Value{95} && reopened.state.find(high.id)->pending());
  TEST_CHECK(server.overrides.at("system").at("monitor").at("cpu_usage_critical_threshold") == 80);
  server.rejectWrites = false;
  TEST_CHECK(reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(high) == pollen::Value{95} && !reopened.changed(high));
  TEST_CHECK(std::get<std::string>(reopened.get(sensor)).empty());

  // A second client may change a different key, but not overwrite a pending edit.
  TEST_CHECK(store.load(model));
  TEST_CHECK(model.set(high, 85) && store.save(model));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == true);
  TEST_CHECK(reopened.get(high) == pollen::Value{85});
  TEST_CHECK(reopened.set(high, 75));
  TEST_CHECK(model.set(high, 70) && store.save(model));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == false);
  TEST_CHECK(!reopenedStore.save(reopened));
  TEST_CHECK(reopened.get(high) == pollen::Value{75});
  TEST_CHECK(reopened.resetPage("monitor") && !reopenedStore.save(reopened));
  TEST_CHECK(reopened.state.find(high.id)->pending());
  TEST_CHECK(reopenedStore.load(reopened) && reopened.get(high) == pollen::Value{70});
  TEST_CHECK(model.set(black, false) && store.save(model));
  TEST_CHECK(reopened.set(high, 65) && reopenedStore.save(reopened));
  TEST_CHECK(reopenedStore.refresh(reopened, reopenedStore.read().value()) == true);
  TEST_CHECK(reopened.get(black) == pollen::Value{false});
  TEST_CHECK(store.load(model) && model.get(high) == pollen::Value{65} && model.get(black) == pollen::Value{false});

  TEST_CHECK(model.set(setting("idle.behavior.lock.timeout"), 12));
  TEST_CHECK(model.set(setting("notification.background_opacity"), 63));
  TEST_CHECK(model.set(setting("notification.show_actions"), false));
  TEST_CHECK(model.set(setting("nightlight.temperature_night"), 6500));
  TEST_CHECK(model.get("nightlight.temperature_day") == pollen::Value{6600});
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides["idle"]["behavior"]["lock"]["timeout"] == 720);
  TEST_CHECK(server.overrides["notification"]["background_opacity"] == 0.63);
  TEST_CHECK(server.overrides["notification"]["show_actions"] == false);
  TEST_CHECK(server.overrides["nightlight"]["temperature_day"] == 6600);
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopened.get("idle.behavior.lock.timeout") == pollen::Value{12});
  TEST_CHECK(reopened.get("notification.background_opacity") == pollen::Value{63});
  TEST_CHECK(reopened.set(setting("nightlight.temperature_day"), 4000));
  TEST_CHECK(reopenedStore.save(reopened));
  TEST_CHECK(server.overrides["nightlight"]["temperature_night"] == 3900);

  // Unknown wire values disable only their own control and survive edits elsewhere.
  const auto& mode = setting("theme.mode");
  server.overrides["theme"]["mode"] = "unrecognized";
  TEST_CHECK(store.load(model) && !model.supported(mode));
  TEST_CHECK(!model.set(mode, std::string("Light")));
  TEST_CHECK(model.resetPage("appearance") && store.save(model));
  TEST_CHECK(server.overrides["theme"]["mode"] == "unrecognized");
  TEST_CHECK(model.set(high, 60) && store.save(model));
  TEST_CHECK(server.overrides["theme"]["mode"] == "unrecognized");
  server.overrides["theme"]["mode"] = "light";
  TEST_CHECK(store.refresh(model, store.read().value()) == true);
  TEST_CHECK(model.supported(mode) && model.get(mode) == pollen::Value{"Light"});

  // A file-defined bar is authoritative, even when its name matches an implicit bar.
  server.base["bar"] = json::parse(R"({"order":["bottom"],"bottom":{"center":["dock"]}})");
  server.base["widget"]["dock"] = {{"appearance", "unknown"}, {"pinned", {"org.example.File"}}};
  TEST_CHECK(store.load(model) && model.bars().size() == 1);
  TEST_CHECK(model.get("bar.position") == pollen::Value{"Top"} && model.get("bar.fit_content") == pollen::Value{false});
  model.selectWidget("dock");
  TEST_CHECK(!model.supported(setting("widget.dock.appearance")));
  TEST_CHECK(model.set(setting("widget.dock.magnification_scale"), 145) && store.save(model));
  TEST_CHECK(server.overrides.at("widget").at("dock") == json::parse(R"({"magnification_scale":1.45})"));
  TEST_CHECK(!server.overrides.contains("bar"));
  TEST_CHECK(model.set(setting("widget.dock.pinned"), pollen::StringList{"org.example.Editor"}));
  server.overrides["widget"]["dock"]["pinned"] = {"org.example.New"};
  TEST_CHECK(!store.save(model));
  TEST_CHECK(
      store.load(model) && model.get("widget.dock.pinned") == pollen::Value{pollen::StringList{"org.example.New"}}
  );
  model.resetWidget();
  TEST_CHECK(
      store.save(model) && model.get("widget.dock.pinned") == pollen::Value{pollen::StringList{"org.example.File"}}
  );

  // A named monitor can use a different match. Never materialize the daemon's inherited fields.
  server.base["bar"] = json::parse(R"({
    "order":["top","work"],"top":{},"work":{"thickness":42,"monitor":{"desk":{"match":"DP-1","enabled":false}}}
  })");
  server.base["widget"]["local"] = {{"type", "clock"}, {"format", "{:%H}"}};
  TEST_CHECK(store.load(model));
  model.selectBar(1);
  TEST_CHECK(!model.deleteBar() && !model.renameBar("renamed"));
  TEST_CHECK(model.get("bar.thickness") == pollen::Value{42} && !model.changed(setting("bar.thickness")));
  model.selectMonitorScope("DP-1");
  TEST_CHECK(model.inherited(setting("bar.thickness")) && model.set(setting("bar.thickness"), 51));
  server.rejectWrites = true;
  TEST_CHECK(!store.save(model) && model.barsPending());
  TEST_CHECK(store.refresh(model, store.read().value()) == false);
  server.rejectWrites = false;
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides.at("bar").at("work").at("monitor") == json::parse(R"({"desk":{"thickness":51}})"));
  model.selectMonitorScope("");
  TEST_CHECK(model.set(setting("bar.thickness"), 34) && store.save(model));
  TEST_CHECK(model.resetPage("bars") && store.save(model));
  TEST_CHECK(model.get("bar.thickness") == pollen::Value{42});
  TEST_CHECK(model.set(setting("bar.thickness"), 45));
  server.overrides["bar"]["work"]["thickness"] = 50;
  TEST_CHECK(!store.save(model) && model.get("bar.thickness") == pollen::Value{45});
  TEST_CHECK(store.load(model) && model.get("bar.thickness") == pollen::Value{50});
  TEST_CHECK(!model.set(setting("bar.margin_ends"), std::string("50%")));
  TEST_CHECK(!model.set(setting("bar.margin_ends"), std::string("px")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("49%")) && store.save(model));
  TEST_CHECK(model.set(setting("bar.start"), pollen::StringList{"local"}) && store.save(model));
  model.selectWidget("local");
  TEST_CHECK(model.set(setting("widget.clock.format"), std::string("{:%M}")) && store.save(model));
  model.resetWidget();
  TEST_CHECK(store.save(model) && model.get("widget.clock.format") == pollen::Value{"{:%H}"});

  // Reordering a shortcut or switching sources must keep fields Settings does not edit.
  server.base["control_center"]["shortcuts"] =
      json::parse(R"([{"type":"wifi","label":"Office"},{"type":"bluetooth"}])");
  server.base["shell"]["session"]["actions"] =
      json::parse(R"([{"action":"lock","shortcut":"L"},{"action":"logout","countdown_seconds":7}])");
  server.base["plugins"]["source"] = json::parse(
      R"([{"name":"official","enabled":true,"location":"one"},{"name":"local","enabled":false,"location":"two"}])"
  );
  TEST_CHECK(store.load(model));
  TEST_CHECK(model.get("plugins.source") == pollen::Value{pollen::StringList{"official"}});
  TEST_CHECK(model.set(setting("control_center.shortcuts"), pollen::StringList{"Bluetooth", "Wi-Fi"}));
  TEST_CHECK(model.set(setting("shell.session.actions"), pollen::StringList{"Log out", "Lock"}));
  TEST_CHECK(model.set(setting("plugins.source"), pollen::StringList{"local"}));
  TEST_CHECK(store.save(model));
  TEST_CHECK(server.overrides["control_center"]["shortcuts"][1]["label"] == "Office");
  TEST_CHECK(server.overrides["shell"]["session"]["actions"][1]["shortcut"] == "L");
  TEST_CHECK(server.overrides["shell"]["session"]["actions"][0]["countdown_seconds"] == 7);
  TEST_CHECK(server.overrides["plugins"]["source"][0]["enabled"] == false);
  TEST_CHECK(server.overrides["plugins"]["source"][1]["location"] == "two");
  TEST_CHECK(reopenedStore.load(reopened));
  TEST_CHECK(reopened.get("plugins.source") == pollen::Value{pollen::StringList{"local"}});
  TEST_CHECK(reopened.get("control_center.shortcuts") == model.get("control_center.shortcuts"));
  TEST_CHECK(reopened.get("shell.session.actions") == model.get("shell.session.actions"));

  // Every desktop token table is a bijection with its choices.
  for (const pollen::Setting& field : pollen::settings()) {
    if (field.storage != pollen::Storage::Desktop) {
      continue;
    }
    for (const auto& [label, wire] : field.desktop.tokens) {
      TEST_CHECK(std::ranges::contains(field.choices, label) && !wire.empty());
    }
    for (const auto& choice : field.choices) {
      pollen::Value item = std::holds_alternative<pollen::StringList>(field.initial)
          ? pollen::Value{pollen::StringList{choice}}
          : pollen::Value{choice};
      const auto wire = pollen::configValue(field, item);
      TEST_CHECK(wire && pollen::displayValue(field, *wire) == item);
    }
  }

  return 0;
}
