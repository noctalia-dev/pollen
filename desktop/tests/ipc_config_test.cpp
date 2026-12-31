#include "app/shell_identity.h"
#include "calendar_accounts_test.h"
#include "config/config_service.h"
#include "config/interface_settings.h"
#include "config/output_config_resolve.h"
#include "config/settings_schema.h"
#include "core/application_identity.h"
#include "i18n/i18n_service.h"
#include "ipc/ipc_service.h"
#include "ipc/server.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/gtk_json.h"
#include "pollen-desktop-ipc/request.h"
#include "screenshot/screenshot_ipc.h"
#include "scripting/plugin_manifest.h"
#include "scripting/plugin_registry.h"
#include "scripting/script_api_context.h"
#include "shell/bar/bar_surface_geometry.h"
#include "shell/bar/widget_action_dispatcher.h"
#include "shell/bar/widget_scope.h"
#include "shell/bar/widgets/plugin_widget.h"
#include "shell/tray/tray_settings.h"
#include "system/process/process.h"
#include "test_check.h"
#include "theme/gtk_theme.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <clocale>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <print>
#include <spawn.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_set>
#include <vector>
#include <wayland-client-protocol.h>

using nlohmann::json;
using pollen::desktop::DesktopIpcServer;

namespace ipc = pollen::desktop::ipc;
namespace cli = pollen::desktop::cli;

void checkHomeControls();
void checkLockAppearance(ConfigService& config, const std::filesystem::path& root);
void checkBarConfig(ConfigService& config);
void checkDesktopWidgetsConfig(const std::filesystem::path& configHome, const std::filesystem::path& overridesPath);

namespace {
  struct TempDir {
    std::filesystem::path path;
    TempDir() {
      std::string tmpl = (std::filesystem::temp_directory_path() / "pollen-ipc-XXXXXX").string();
      char* created = ::mkdtemp(tmpl.data());
      TEST_CHECK(created != nullptr);
      path = created;
    }
    ~TempDir() {
      std::error_code ec;
      std::filesystem::remove_all(path, ec);
    }
  };
} // namespace

namespace ipc_test {
  void writeFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path);
    out << content;
  }

  std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }

  ipc::Deadline soon() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }
} // namespace ipc_test

using ipc_test::readFile;
using ipc_test::soon;
using ipc_test::writeFile;

namespace {

  void checkCompletions(const char* msg, const std::string& socket, const std::atomic<int>& queries) {
    process::RunOptions options{
        .timeout = std::chrono::seconds(1), .env = {{"POLLEN_DESKTOP_SOCKET", socket}}, .stdinData = ""
    };
    const auto complete = [&](std::initializer_list<const char*> words, int status = 0) {
      std::vector<std::string> args{msg, "complete", "--"};
      args.insert(args.end(), words.begin(), words.end());
      auto reply = process::runSync(args, options);
      TEST_CHECK(!reply.timedOut && reply.exitCode == status && reply.err.empty());
      return std::move(reply.out);
    };

    const auto help = process::runSync(std::vector<std::string>{msg, "--help"}, options);
    TEST_CHECK(help && help.out.contains("screenshot-region") && !help.out.contains("\n  complete "));
    TEST_CHECK(complete({"scr"}).contains("screenshot-region\t"));
    TEST_CHECK(complete({"color-scheme-set", "builtin", "Ros"}) == "Rosé Pine");
    TEST_CHECK(complete({"notification-show", "--urgency", "cr"}) == "critical");
    TEST_CHECK(complete({"screenshot-region", "--format=jp"}) == "--format=jpeg");
    TEST_CHECK(complete({"workspace-cycle", "ne"}) == "next");
    TEST_CHECK(complete({"screenshot-output", "--pi"}).starts_with("--pick"));
    TEST_CHECK(complete({"dmenu", "-p", ""}).empty());
    TEST_CHECK(complete({"config-get", ""}).empty());
    TEST_CHECK(complete({"notification-show", "--", "--u"}).empty());
    TEST_CHECK(complete({"unknown", ""}).empty());
    TEST_CHECK(complete({"screenshot-region", "--format", "png", "--for"}).empty());
    TEST_CHECK(complete({"annotate", ""}, 2).empty());
    TEST_CHECK(complete({"wallpaper-set", ""}, 2).empty());
    TEST_CHECK(complete({"wallpaper-set", "DP-1", ""}, 2).empty());
    TEST_CHECK(complete({"wallpaper-set", "DP-1", "image.png", ""}).empty());
    TEST_CHECK(complete({"screenshot-region", "--directory", ""}, 2).empty());
    TEST_CHECK(complete({"screenshot-region", "--pipe-command", ""}, 3).empty());
    TEST_CHECK(queries == 0);

    TEST_CHECK(complete({"plugin-enable", ""}) == "a/off" && queries == 1);
    TEST_CHECK(complete({"plugin-disable", "a/"}) == "a/on" && queries == 2);
    TEST_CHECK(complete({"plugin-dispatch", ""}) == "a/on:" && queries == 3);
    TEST_CHECK(complete({"plugin-dispatch", "a/on:"}).empty() && queries == 3);

    IpcService idle;
    DesktopIpcServer stalled(socket + ".idle", idle);
    options.env.front().value = stalled.socketPath();
    TEST_CHECK(complete({"plugin-enable", ""}).empty());
    TEST_CHECK(stalled.start());
    TEST_CHECK(complete({"plugin-enable", ""}).empty());
  }

  void checkPluginWidgets(ConfigService& config, const std::filesystem::path& root) {
    auto& registry = scripting::PluginRegistry::instance();
    std::filesystem::create_directories(root / "recorder/translations");
    writeFile(root / "recorder/translations/en.json", R"({
      "mode": "Mode", "remote": "Remote", "credentials": "Credentials", "token": "Access token"
    })");
    writeFile(root / "recorder/tile.luau", "");
    const auto path = root / "recorder/plugin.toml";
    const std::string base = R"(
id = "test/recorder"
name = "Recorder"
version = "1.0.0"
plugin_api = 1
author = "test"
tags = []
icon = "video"
[[widget]]
id = "tile"
entry = "tile.luau"
capabilities = { text = false, actions = false }
[[widget.setting]]
key = "mode"
type = "select"
label_key = "mode"
section = "essential"
default = "remote"
options = [{value = "remote", label_key = "remote"}]
[[widget.setting]]
key = "token"
type = "string"
label_key = "token"
secret = true
section = "credentials"
visible_when = { key = "mode", values = ["remote"] }
[[service]]
id = "service"
entry = "tile.luau"
)";
    const std::string control = R"(
[[control]]
id = "record"
entry = "tile.luau"
)";
    std::string error;
    const auto parse = [&](const std::string& extra) {
      writeFile(path, base + extra);
      return scripting::parsePluginManifest(path, &error);
    };
    const auto legacy = parse("[[shortcut]]\nid = 'record'\nentry = 'tile.luau'\n");
    TEST_CHECK(legacy && std::ranges::none_of(legacy->entries, [](const auto& entry) {
                 return entry.kind == scripting::PluginEntryKind::Control;
               }));
    TEST_CHECK(!parse(control + control) && error.contains("duplicate entry id"));
    const std::string extraSetting = "[[widget.setting]]\nlabel_key = 'token'\n";
    for (const auto* key : {"type", "enabled", "background", "font.scale", "actions", "enable_scroll"}) {
      TEST_CHECK(!parse(extraSetting + "key = '" + key + "'") && error.contains("reserved"));
    }
    TEST_CHECK(!parse(extraSetting + "key = 'extra'\nadvanced = true") && error.contains("section"));
    TEST_CHECK(!parse(extraSetting + "key = 'mode'") && error.contains("duplicate"));
    TEST_CHECK(
        !parse("[[widget]]\nid = 'other'\nentry = 'tile.luau'\ncapabilities = { icon = 1 }")
        && error.contains("capabilities")
    );
    for (const auto* value : {"42", "'wide'"}) {
      TEST_CHECK(!parse(control + "presentation = " + value));
      TEST_CHECK(error == R"(control entry 'record': presentation must be "tile" or "card")");
    }
    for (const auto* presentation : {"", "presentation = 'tile'"}) {
      const auto manifest = parse(control + presentation);
      TEST_CHECK(manifest);
      const auto record = std::ranges::find(manifest->entries, "record", &scripting::PluginEntry::id);
      TEST_CHECK(record != manifest->entries.end() && record->kind == scripting::PluginEntryKind::Control);
      TEST_CHECK(record->controlPresentation == scripting::ControlPresentation::Tile);
    }
    TEST_CHECK(parse(control + R"(
[[control]]
id = "counter"
entry = "tile.luau"
presentation = "card"
)"));
    registry.setSources({root});
    const auto dump = config.configDumpJson();
    const auto& types = dump.at("widget_types");
    const auto isTile = [](const json& type) { return type.at("type") == "test/recorder:tile"; };
    const auto tile = std::ranges::find_if(types, isTile);
    TEST_CHECK(tile != types.end() && tile->at("label") == "Recorder" && tile->at("icon") == "video");
    TEST_CHECK(!tile->at("capabilities").at("text").get<bool>() && tile->at("capabilities").at("icon") == true);
    const auto& fields = tile->at("fields");
    const auto field = [&](std::string_view key) {
      return std::ranges::find_if(fields, [&](const json& row) { return row.at("key") == key; });
    };
    TEST_CHECK(field("actions") == fields.end() && field("font.weight") == fields.end());
    const auto background = field("background");
    TEST_CHECK(background != fields.end() && background->at("control") == "bool");
    TEST_CHECK(background->at("section") == "appearance" && background->at("inherits_from_bar") == true);
    TEST_CHECK(field("mode") != fields.end() && field("mode")->at("section") == "essential");
    TEST_CHECK(field("mode")->at("options").at(0).at("label") == "Remote");
    const auto token = field("token");
    TEST_CHECK(token != fields.end() && token->at("secret") == true && token->at("label") == "Access token");
    TEST_CHECK(token->at("section_label") == "Credentials");
    TEST_CHECK(token->at("visible_when").at("any").at(0).at("key") == "mode");
    for (const auto& type : types) {
      if (type.at("plugin") == true) {
        continue;
      }
      const auto& settings = type.at("fields");
      TEST_CHECK(std::ranges::any_of(settings, [](const json& row) { return row.at("section") == "essential"; }));
      TEST_CHECK(std::ranges::any_of(settings, [](const json& row) {
        return row.at("key") == "enabled" && row.at("section") == "header";
      }));
      TEST_CHECK(!type.at("label").get_ref<const std::string&>().starts_with("!!"));
      for (const auto& row : settings) {
        TEST_CHECK(!row.at("label").get_ref<const std::string&>().starts_with("!!"));
        TEST_CHECK(!row.at("section_label").get_ref<const std::string&>().starts_with("!!"));
      }
    }
    const auto pluginControls = [](const json& snapshot) {
      auto controls = json::array();
      for (const auto& row : snapshot.at(ipc::control_center::kControls)) {
        if (row.at("id").get_ref<const std::string&>().starts_with("test/recorder:")) {
          controls.push_back(row);
        }
      }
      return controls;
    };
    const auto controls = pluginControls(dump);
    TEST_CHECK(controls.size() == 2);
    for (const auto& [id, presentation] : {std::pair{"record", "tile"}, std::pair{"counter", "card"}}) {
      const json expected = {
          {"id", std::string("test/recorder:") + id},
          {"label", std::string("Recorder · ") + id},
          {"icon", "video"},
          {"presentation", presentation},
          {"available", true}
      };
      TEST_CHECK(std::ranges::contains(controls, expected));
    }
    TEST_CHECK(dump.at("plugin_types").empty());
    TEST_CHECK(parse(R"(
[[setting]]
key = "mode"
type = "select"
label_key = "mode"
default = "remote"
options = [{value = "remote", label_key = "remote"}, {value = "local", label_key = "mode"}]
[[panel]]
id = "panel"
entry = "tile.luau"
width = 300
height = 200
position = "center"
[[panel.setting]]
key = "mode"
type = "string"
label_key = "token"
[[panel.setting]]
key = "size"
type = "int"
label_key = "token"
default = 2
min = 1
max = 4
)"));
    registry.scan();
    // Writes are validated against the configured sources, not this registry.
    config.addPluginSource({.kind = PluginSourceKind::Path, .name = "fixture", .location = root.string()});
    config.setPluginEnabled("test/recorder", true);
    const auto pluginTypes = config.configDumpJson().at("plugin_types");
    TEST_CHECK(pluginTypes.size() == 1 && pluginTypes[0].at("type") == "test/recorder");
    auto keys = json::array();
    for (const auto& row : pluginTypes[0].at("fields")) {
      TEST_CHECK(!row.at("label").get_ref<const std::string&>().starts_with("!!"));
      TEST_CHECK(!row.at("section_label").get_ref<const std::string&>().starts_with("!!"));
      keys.push_back(row.at("key"));
    }
    TEST_CHECK(
        keys == json({"mode", "size", "panel_placement", "panel_position", "panel_layer", "panel_open_near_click"})
    );
    TEST_CHECK(pluginTypes[0].at("fields")[0].at("control") == "select");
    TEST_CHECK(pluginTypes[0].at("fields")[3].at("default") == "center");
    const auto write = [&](const json& set, const json& unset = nullptr) {
      return config.applyOverridesJson(set, unset, false).has_value();
    };
    const auto& stored = config.config().plugins.pluginSettings;
    TEST_CHECK(write({{"plugin_settings.test/recorder.mode", "local"}, {"plugin_settings.test/recorder.size", 3}}));
    TEST_CHECK(std::get<std::string>(stored.at("test/recorder").at("mode")) == "local");
    TEST_CHECK(!write({{"plugin_settings.test/recorder.size", 9}}));
    TEST_CHECK(write({{"plugin_settings.test/recorder.size", 2}}));
    TEST_CHECK(!stored.at("test/recorder").contains("size"));
    TEST_CHECK(write(nullptr, json::array({"plugin_settings.test/recorder.mode"})));
    TEST_CHECK(!stored.contains("test/recorder") || stored.at("test/recorder").empty());
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
    registry.setEnabledFilter(std::unordered_set<std::string>{});
    const auto disabled = config.configDumpJson();
    TEST_CHECK(std::ranges::none_of(disabled.at("widget_types"), isTile));
    TEST_CHECK(pluginControls(disabled).empty());
    registry.setSources({});
    registry.setEnabledFilter(std::nullopt);
  }

  void checkGtkThemes(ConfigService& config, const std::filesystem::path& data) {
    using pollen::desktop::theme::GtkThemeSync;
    GtkThemeSync gtk(config);
    const auto theme = data / "themes" / "Test Theme";
    writeFile(theme / "gtk-3.24/gtk.css", "");
    writeFile(theme / "gtk-4.0/gtk.css", "");
    writeFile(data / "themes/Missing CSS/gtk-3.0/index.theme", "");
    auto catalog = gtk.catalog();
    TEST_CHECK(catalog.themes.at("Test Theme").gtk3 && catalog.themes.at("Test Theme").gtk4);
    TEST_CHECK(!catalog.themes.contains("Missing CSS"));
    const bool alreadyInstalled = catalog.themes.contains("follow");
    writeFile(data / "themes/adw-gtk3/gtk-3.0/gtk.css", "");
    writeFile(data / "themes/adw-gtk3-dark/gtk-3.0/gtk.css", "");
    catalog = gtk.catalog();
    TEST_CHECK(catalog.themes.at("adw-gtk3").gtk3 && catalog.themes.at("adw-gtk3-dark").gtk3);
    TEST_CHECK(catalog.themes.contains("follow") == alreadyInstalled);
    writeFile(data / "themes/follow/gtk-3.0/gtk.css", "");
    TEST_CHECK(gtk.catalog().themes.at("follow").gtk3);
    if (!catalog.writable) {
      return; // The GNOME schema is optional.
    }
    g_autoptr(GSettings) prefs = g_settings_new("org.gnome.desktop.interface");
    const auto current = [&] -> std::optional<std::string> {
      g_autoptr(GVariant) value = g_settings_get_user_value(prefs, "gtk-theme");
      if (value) {
        return g_variant_get_string(value, nullptr);
      }
      return {};
    };
    const auto select = [&](const char* id) {
      TEST_CHECK(config.applyOverridesJson(json{{"theme.gtk_theme", id}}, nullptr, false));
      gtk.apply();
    };
    gtk.apply();
    g_autofree char* defaultTheme = g_settings_get_string(prefs, "gtk-theme");
    TEST_CHECK(gtk.catalog().current == defaultTheme && !current());
    TEST_CHECK(g_settings_set_string(prefs, "gtk-theme", "adw-gtk3-dark"));
    auto reply = json(gtk.catalog());
    const auto inherited = reply.get<ipc::gtk::Catalog>();
    TEST_CHECK(inherited.current == "adw-gtk3-dark" && config.config().theme.gtkTheme.empty());
    reply.erase("current");
    const auto previous = reply.get<ipc::gtk::Catalog>();
    TEST_CHECK(previous.current.empty() && previous.writable && previous.themes == inherited.themes);
    select("adw-gtk3");
    TEST_CHECK(gtk.catalog().current == "adw-gtk3");
    select("");
    TEST_CHECK(gtk.catalog().current == "adw-gtk3-dark" && config.config().theme.gtkTheme.empty());
    g_settings_reset(prefs, "gtk-theme");
    select("Test Theme");
    gtk.apply();
    TEST_CHECK(current() == "Test Theme");
    select("");
    TEST_CHECK(gtk.catalog().current == defaultTheme && !current());
    TEST_CHECK(g_settings_set_string(prefs, "gtk-theme", "Before"));
    select("Missing CSS");
    TEST_CHECK(current() == "Before");
    select("adw-gtk3-dark");
    TEST_CHECK(current() == "adw-gtk3-dark");
    select("follow");
    TEST_CHECK(current() == "follow");
    select("");
    TEST_CHECK(current() == "Before");
    select("Test Theme");
    TEST_CHECK(g_settings_set_string(prefs, "gtk-theme", "External"));
    GtkThemeSync restarted(config);
    restarted.apply();
    TEST_CHECK(restarted.catalog().changedExternally && current() == "External");
    select("");
    TEST_CHECK(gtk.catalog().current == "External" && current() == "External");
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
    g_settings_reset(prefs, "gtk-theme");
  }

  void checkIconTheme(ConfigService& config, const std::filesystem::path& home, const std::filesystem::path& data) {
    for (const char* id : {"Test-interface", "Test-gtk3", "Test-gtk4"}) {
      writeFile(data / "icons" / id / "index.theme", "[Icon Theme]\nName=Sample\nDirectories=scalable/apps\n");
    }
    const auto gtk3 = home / "gtk-3.0/settings.ini";
    writeFile(home / "gtk-4.0/settings.ini", "[Settings]\ngtk-icon-theme-name=Test-gtk4\ngtk-font-name=Test Four 13\n");
    writeFile(gtk3, "[Settings]\ngtk-icon-theme-name=\"Test-gtk3\"\ngtk-font-name=\"Test Three Bold 11\"\n");

    if (g_autoptr(GSettings) prefs = pollen::desktop::config::interfaceSettings("icon-theme")) {
      TEST_CHECK(g_settings_set_string(prefs, "icon-theme", "Test-interface"));
      config.forceReload();
      TEST_CHECK(config.iconTheme() == "Test-interface");
      TEST_CHECK(g_settings_set_string(prefs, "icon-theme", "Test-uninstalled"));
    }
    config.forceReload();
    TEST_CHECK(config.iconTheme() == "Test-gtk3" && config.fontFamilies().regular == "Test Three");
    writeFile(gtk3, "[Settings]\ngtk-icon-theme-name=../icons\n");
    TEST_CHECK(config.refreshInterfaceSettings() && config.iconTheme() == "Test-gtk4");
    TEST_CHECK(!config.refreshInterfaceSettings());
    TEST_CHECK(config.fontFamilies().regular == "Test Four" && !config.fontFamilies().monospace.empty());
    TEST_CHECK(config.config().shell.iconTheme.empty());
    TEST_CHECK(config.configDumpJson().at(ipc::gtk::systemIconTheme) == "Test-gtk4");
  }

  void checkInterfaceSync(ConfigService& config) {
    using pollen::desktop::config::interfaceSettings;
    using pollen::desktop::theme::GtkThemeSync;
    g_autoptr(GSettings) prefs = interfaceSettings("icon-theme");
    g_autoptr(GSettings) cursor = interfaceSettings("cursor-theme");
    g_autoptr(GSettings) size = interfaceSettings("cursor-size", G_VARIANT_TYPE_INT32);
    if (!prefs || !cursor || !size) {
      return; // GSettings is optional.
    }
    const auto value = [&](const char* key) -> std::string {
      g_autofree char* current = g_settings_get_string(prefs, key);
      return current;
    };
    GtkThemeSync sync(config);
    sync.apply();
    TEST_CHECK(value("icon-theme") == "Test-uninstalled");
    const auto icons = [&](const char* name) {
      TEST_CHECK(config.applyOverridesJson(json{{"shell.icon_theme", name}}, nullptr, false));
      sync.apply();
    };
    icons("Test-gtk3");
    TEST_CHECK(value("icon-theme") == "Test-gtk3");
    icons("Test-interface");
    TEST_CHECK(value("icon-theme") == "Test-interface");
    icons("");
    TEST_CHECK(value("icon-theme") == "Test-uninstalled" && config.iconTheme() == "Test-gtk4");
    icons("Test-interface");
    TEST_CHECK(g_settings_set_string(prefs, "icon-theme", "Test-gtk3"));
    GtkThemeSync restarted(config);
    restarted.apply();
    TEST_CHECK(value("icon-theme") == "Test-gtk3");
    icons("");
    TEST_CHECK(value("icon-theme") == "Test-gtk3" && config.iconTheme() == "Test-gtk3");
    TEST_CHECK(g_settings_set_string(prefs, "icon-theme", "Test-uninstalled"));
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));

    constexpr ipc::gtk::PointerChanges both{.theme = true, .size = true};
    json overrides = {{"input", {{"cursor", {{"theme", "Custom"}, {"size", 38}}}}}};
    TEST_CHECK(g_settings_set_int(size, "cursor-size", 16));
    TEST_CHECK(sync.applyPointer(overrides, {.theme = true}));
    TEST_CHECK(value("cursor-theme") == "Custom" && g_settings_get_int(size, "cursor-size") == 16);
    TEST_CHECK(sync.applyPointer(overrides, {.size = true}));
    TEST_CHECK(g_settings_get_int(size, "cursor-size") == 38);
    TEST_CHECK(g_settings_set_string(cursor, "cursor-theme", "External"));
    overrides["input"]["cursor"]["size"] = 39;
    TEST_CHECK(restarted.applyPointer(overrides, {.size = true}));
    TEST_CHECK(value("cursor-theme") == "External" && g_settings_get_int(size, "cursor-size") == 39);
    TEST_CHECK(restarted.applyPointer(json::object(), both));
    TEST_CHECK(value("cursor-theme") == "External" && g_settings_get_int(size, "cursor-size") == 16);
    g_settings_reset(cursor, "cursor-theme");
    g_settings_reset(size, "cursor-size");
    TEST_CHECK(sync.applyPointer(overrides, both));
    TEST_CHECK(sync.applyPointer(json::object(), both));
    TEST_CHECK(!g_settings_get_user_value(cursor, "cursor-theme") && !g_settings_get_user_value(size, "cursor-size"));
    overrides["input"]["cursor"]["size"] = -1;
    TEST_CHECK(!sync.applyPointer(overrides, both));
    TEST_CHECK(!g_settings_get_user_value(cursor, "cursor-theme"));
  }

  void checkFontSync(ConfigService& config) {
    using pollen::desktop::config::interfaceSettings;
    using pollen::desktop::theme::GtkThemeSync;
    g_autoptr(GSettings) prefs = interfaceSettings("font-name");
    g_autoptr(GSettings) mono = interfaceSettings("monospace-font-name");
    if (!prefs || !mono) {
      return; // GSettings is optional.
    }
    const auto value = [&](const char* key) -> std::string {
      g_autofree char* current = g_settings_get_string(prefs, key);
      return current;
    };
    TEST_CHECK(g_settings_set_string(prefs, "font-name", "Before 11"));
    TEST_CHECK(g_settings_set_string(prefs, "monospace-font-name", "Before Mono 10"));
    TEST_CHECK(config.refreshInterfaceSettings());
    TEST_CHECK(config.fontFamilies().regular == "Before" && config.fontFamilies().monospace == "Before Mono");
    const auto initialMono = value("monospace-font-name");
    // Upgrading with an existing family must not take over the shared preference.
    TEST_CHECK(config.applyOverridesJson(json{{"shell.font.family", "Existing"}}, nullptr, false));
    GtkThemeSync fonts(config);
    fonts.apply();
    TEST_CHECK(value("font-name") == "Before 11");
    const auto change = [&](const json& fields) {
      TEST_CHECK(config.applyOverridesJson(fields, nullptr, false));
      fonts.apply();
    };
    change({{"shell.font.family", "Inter"}});
    TEST_CHECK(value("font-name") == "Inter 10" && value("monospace-font-name") == initialMono);
    change({{"shell.font.monospace", "Fira Code"}});
    TEST_CHECK(value("monospace-font-name") == "Fira Code 10");
    change({{"shell.font.size", 11.25}});
    TEST_CHECK(value("font-name") == "Inter 11.25" && value("monospace-font-name") == "Fira Code 11.25");
    TEST_CHECK(g_settings_set_string(prefs, "font-name", "External 12"));
    change({{"bar.default.font.family", "Local"}});
    TEST_CHECK(config.config().bars.front().font.family == "Local");
    GtkThemeSync restarted(config);
    restarted.apply();
    TEST_CHECK(value("font-name") == "External 12" && value("monospace-font-name") == "Fira Code 11.25");
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
    restarted.apply();
    TEST_CHECK(value("font-name") == "External 12" && value("monospace-font-name") == initialMono);
    TEST_CHECK(config.fontFamilies().regular == "External" && config.fontFamilies().monospace == "Before Mono");
    TEST_CHECK(config.applyOverridesJson(json{{"shell.font.size", 12}}, nullptr, false));
    restarted.apply();
    TEST_CHECK(value("font-name") == "External 12" && value("monospace-font-name") == "Before Mono 12");
    TEST_CHECK(config.applyOverridesJson(json{{"shell.font.monospace", "Fira Code"}}, nullptr, false));
    restarted.apply();
    TEST_CHECK(config.applyOverridesJson(nullptr, json::array({"shell.font.monospace"}), false));
    restarted.apply();
    TEST_CHECK(value("monospace-font-name") == "Before Mono 12");
    TEST_CHECK(g_settings_set_string(prefs, "font-name", "Another 11"));
    TEST_CHECK(config.applyOverridesJson(json{{"bar.default.font.family", "Local"}}, nullptr, false));
    restarted.apply();
    GtkThemeSync afterRestart(config);
    afterRestart.apply();
    TEST_CHECK(value("font-name") == "Another 11");
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));
    afterRestart.apply();
    TEST_CHECK(value("font-name") == "Another 11" && value("monospace-font-name") == initialMono);
    g_settings_reset(prefs, "monospace-font-name");
    g_settings_reset(prefs, "font-name");
  }

  void checkWidgetActions(ConfigService& config) {
    using namespace pollen::desktop::bar;
    namespace actions = ipc::widget_actions;
    BarConfig base;
    base.startWidgets = {makeGroupToken("sound")};
    base.groups = {BarGroup{.id = "sound", .members = {"speaker", "mic"}}};
    BarMonitorOverride monitor;
    monitor.widgets["mic"].settings["device"] = std::string("output");
    monitor.endWidgets = std::vector<std::string>{"local"};
    TEST_CHECK(opensMonitorSettings(base, monitor, "mic"));
    TEST_CHECK(!opensMonitorSettings(base, monitor, "speaker"));
    TEST_CHECK(opensMonitorSettings(base, monitor, "local"));
    monitor.name = "desk";
    monitor.match = "HDMI-A-1";
    monitor.widgets["tray"].settings["drawer_columns"] = std::int64_t{5};
    monitor.widgets["tray"].settings["pinned"] = std::vector<std::string>{"local"};
    monitor.widgets["dock"].settings["enabled"] = true;
    pollen::desktop::config::applyBarMonitorOverride(base, monitor);
    base.groups.front().members.push_back("tray");
    base.groups.front().padding = 11;
    const auto groupedTray = tray::resolvedTrayOptions(config.config(), base, "tray");
    TEST_CHECK(groupedTray.options.panelGridColumns == 5);
    TEST_CHECK(groupedTray.background.enabled && groupedTray.background.padding == 11);
    base.startWidgets = {"tray"};
    TEST_CHECK(!tray::resolvedTrayOptions(config.config(), base, "tray").background.enabled);
    TEST_CHECK(
        widgetSettingPath(base, "tray", "pinned")
        == std::vector<std::string>({"bar", "default", "monitor", "desk", "widget", "tray", "pinned"})
    );
    TEST_CHECK(widgetSettingPath(base, "dock", "pinned") == std::vector<std::string>({"widget", "dock", "pinned"}));
    const auto metadata = config.configDumpJson().at(actions::root);
    const auto& dock = metadata.at(actions::types).at("dock");
    TEST_CHECK(dock.at(actions::defaults).at("middle") == cli::msg::settingsOpenWidget.name);
    TEST_CHECK(std::ranges::none_of(dock.at(actions::reserved), [](const json& key) { return key == "middle"; }));
    TEST_CHECK(std::ranges::any_of(dock.at(actions::reserved), [](const json& key) { return key == "left"; }));
    TEST_CHECK(std::ranges::any_of(metadata.at(actions::commands), [](const json& command) {
      return command.at(actions::verb) == cli::msg::settingsOpenWidget.name && command.at(actions::required) == false;
    }));

    const auto changed = config.applyOverridesJson(
        json{
            {"widget.mic.type", "volume"},
            {"widget.mic.device", "input"},
            {"widget.mic.actions.scroll_up", "none"},
            {"bar.default.monitor.desk.widget.mic.device", "output"}
        },
        nullptr, false
    );
    TEST_CHECK(changed);
    TEST_CHECK(changed->at(actions::root).at(actions::instances).at("mic").at("scroll_up") == "mic-volume-up");
    TEST_CHECK(
        changed->at(actions::root).at(actions::monitors).at("default").at("desk").at("mic").at("scroll_up")
        == "volume-up"
    );
    TEST_CHECK(
        config.configDumpJson().at(actions::root).at(actions::monitors)
        == changed->at(actions::root).at(actions::monitors)
    );
    TEST_CHECK(changed->at("effective").at("widget").at("mic").at("actions").at("scroll_up") == "none");
    TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));

    scripting::ScriptApiContext api;
    WidgetConfig widget{.type = "test/gestures:tile"};
    PluginWidget plugin({.entryId = widget.type, .scriptApi = api}, "default", "", false);
    WidgetActionBindings::ActionTable bar{{"middle", "none"}};
    auto& overrides = widget.tables["actions"];
    overrides = {{"left", "none"}, {"scroll_left", "none"}, {"middle", "panel-toggle launcher"}};
    const auto resolve = [&] { plugin.resolveGestureBindings(widget.type, &widget, &bar, "bar.default", nullptr); };
    resolve();
    plugin.create();
    const auto& bindings = plugin.gestureBindings();
    auto* inner = static_cast<InputArea*>(plugin.root());
    auto* outer = static_cast<InputArea*>(plugin.outerNode());
    const auto left = InputArea::scrollDirectionMask(InputArea::ScrollDirection::Left);
    const auto right = InputArea::scrollDirectionMask(InputArea::ScrollDirection::Right);
    TEST_CHECK(!inner->acceptsButton(BTN_LEFT) && !bindings.find(Gesture::Left));
    TEST_CHECK(!inner->acceptsButton(BTN_MIDDLE) && bindings.find(Gesture::Middle));
    TEST_CHECK((inner->acceptedScrollDirections() & (left | right)) == right);
    const auto scroll = [&](int notches) {
      return outer->dispatchAxis(
          0, 0, WL_POINTER_AXIS_HORIZONTAL_SCROLL, WL_POINTER_AXIS_SOURCE_WHEEL, 0, notches, 120 * notches,
          static_cast<float>(notches)
      );
    };
    TEST_CHECK(scroll(-1) && !scroll(1));
    std::string panel;
    plugin.setPanelToggleCallback([&](std::string_view id, auto...) { panel = id; });
    overrides["scroll_left"] = "panel-toggle launcher";
    resolve();
    TEST_CHECK(scroll(-1) && panel == "launcher");
    overrides.clear();
    resolve();
    TEST_CHECK(inner->acceptsButton(BTN_LEFT) && (inner->acceptedScrollDirections() & left));
    TEST_CHECK(!scroll(-1));
    TEST_CHECK(!inner->acceptsButton(BTN_MIDDLE) && !bindings.find(Gesture::Middle));
    bar.clear();
    resolve();
    TEST_CHECK(
        bindings.find(Gesture::Middle) && bindings.find(Gesture::Middle)->verb == cli::msg::settingsOpenWidget.name
    );
  }

} // namespace

static void checkClients(
    int argc, char** argv, const TempDir& tmp, const std::atomic<int>& pluginQueries, const std::string& socketPath,
    const std::filesystem::path& overridesPath
);

namespace {
  // Settings' own tests run on a saved copy of the schema.
  void checkSavedSchema() {
    // The desktop runs in the user's locale. A decimal comma must not cut limits short. Does nothing without the
    // locale.
    std::setlocale(LC_NUMERIC, "fr_FR.UTF-8");
    const auto schema = pollen::desktop::config::settingsSchemaJson();
    std::setlocale(LC_NUMERIC, "C");
    std::ifstream file(POLLEN_DESKTOP_SCHEMA);
    // Negated: a file that does not parse compares neither equal nor unequal.
    if (!(json::parse(file, nullptr, false) == schema)) {
      std::ofstream("desktop_schema.json") << schema.dump(2) << '\n';
      std::println(
          stderr, "copy {}/desktop_schema.json to {}", std::filesystem::current_path().string(), POLLEN_DESKTOP_SCHEMA
      );
      TEST_CHECK(false);
    }
  }
} // namespace

int main(int argc, char** argv) {
  checkSavedSchema();
  TempDir tmp;
  const auto configHome = tmp.path / "config";
  const auto stateHome = tmp.path / "state";
  const auto dataHome = tmp.path / "data";
  const auto overridesPath = stateHome / "pollen" / "pollen.toml";
  const auto socketPath = (tmp.path / "pollen-desktop.sock").string();

  ::setenv("GSETTINGS_BACKEND", "memory", 1);
  ::setenv("HOME", tmp.path.c_str(), 1);
  ::setenv("XDG_RUNTIME_DIR", tmp.path.c_str(), 1);
  ::setenv("XDG_CONFIG_HOME", configHome.c_str(), 1);
  ::setenv("XDG_STATE_HOME", stateHome.c_str(), 1);
  ::setenv("XDG_CACHE_HOME", (tmp.path / "cache").c_str(), 1);
  ::setenv("XDG_DATA_HOME", dataHome.c_str(), 1);
  ::setenv("XDG_CONFIG_DIRS", (tmp.path / "sys").c_str(), 1);

  setApplicationIdentity(shellApplicationIdentity());
  i18n::Service::instance().init("en");
  checkDesktopWidgetsConfig(configHome, overridesPath);
  checkHomeControls();

  ConfigService config;
  checkLockAppearance(config, tmp.path);
  checkGtkThemes(config, dataHome);
  checkIconTheme(config, configHome, dataHome);
  checkInterfaceSync(config);
  checkFontSync(config);
  checkBarConfig(config);
  checkWidgetActions(config);
  checkPluginWidgets(config, tmp.path / "plugins");

  writeFile(
      configHome / "pollen" / "00-base.toml",
      "[theme]\nmode = \"dark\"\nbuiltin = \"Pollen\"\ncustom_palette = \"/tmp/mine.json\"\n\n"
      "[theme.templates]\nbuiltin_ids = [\"gtk3\", \"qt\"]\n"
  );

  writeFile(
      configHome / "pollen" / "01-bars.toml",
      "[shell.screen_frame]\nthickness = 80\n"
      "[shell.screen_frame.monitor.DP-1]\nthickness = 0\n"
      "[shell.screen_frame.monitor.backup]\nmatch = \"DP-2\"\n"
      "[shell.screen_frame.monitor.desk]\nmatch = \"Studio\"\nthickness = 8\n"
      "[bar.default]\nposition = \"right\"\nthickness = 34\nmargin_edge = 9\n"
      "margin_ends = 16\nmargin_opposite_edge = 3\n"
      "[bar.default.monitor.desk]\nauto_hide = \"smart\"\n"
  );
  config.forceReload();
  {
    TEST_CHECK(config.config().theme.customPalette.empty());
    TEST_CHECK(config.config().bars.size() == 1);
    auto bar = config.config().bars.front();
    TEST_CHECK(!bar.fitContent && bar.startWidgets == BarConfig{}.startWidgets);
    using pollen::desktop::config::resolveScreenFrameThickness;
    const auto& frame = config.config().shell.screenFrame;
    WaylandOutput output;
    output.connectorName = "DP-1";
    TEST_CHECK(resolveScreenFrameThickness(frame, output) == 0);
    output.connectorName = "DP-3";
    TEST_CHECK(resolveScreenFrameThickness(frame, output) == 32);
    output.model = "Studio";
    TEST_CHECK(resolveScreenFrameThickness(frame, output) == 8);
    output.connectorName = "DP-2";
    TEST_CHECK(resolveScreenFrameThickness(frame, output) == 32); // First match omits thickness.
    TEST_CHECK(bar.monitorOverrides.size() == 1);
    const auto fixed = computeBarSurfaceSpec(bar);
    TEST_CHECK(fixed.marginRight == 9 && fixed.surfaceWidth == 34 && fixed.exclusiveZone == 37);
    TEST_CHECK(fixed.marginTop == 16 && fixed.marginBottom == 16);
    TEST_CHECK(reservedBarEdgeDistance(bar) == 46);

    pollen::desktop::config::applyBarMonitorOverride(bar, bar.monitorOverrides.front());
    const auto sliding = computeBarSurfaceSpec(bar);
    TEST_CHECK(sliding.marginRight == 0 && sliding.surfaceWidth == 43 && sliding.exclusiveZone == 46);
    TEST_CHECK(reservedBarEdgeDistance(bar) == 46);
    const auto body = barBodyRect(bar, static_cast<int>(sliding.surfaceWidth), 768);
    TEST_CHECK(body.x == 0 && body.width == 34 && body.y == 16 && body.height == 736);
  }
  {
    BarConfig bar;
    bar.position = "bottom";
    bar.thickness = 35;
    bar.marginEnds = LengthSpec::fromPixels(0);
    bar.concaveEdgeCorners = true;
    bar.radiusTopLeft = 24;
    bar.radiusTopRight = 8;
    const auto full = computeBarSurfaceSpec(bar);
    TEST_CHECK(full.surfaceHeight == 35 && full.exclusiveZone == 35);
    const auto body = barBodyRect(bar, 1280, static_cast<int>(full.surfaceHeight));
    TEST_CHECK(body.y == 0 && body.height == 35);

    bar.marginEnds = LengthSpec::fromPixels(12);
    bar.radiusBottomLeft = 7;
    bar.radiusBottomRight = 20;
    const auto inset = computeBarSurfaceSpec(bar);
    TEST_CHECK(inset.marginLeft == 12 && inset.marginRight == 12);
    const auto insetBody = barBodyRect(bar, 1280 - inset.marginLeft - inset.marginRight, 35);
    TEST_CHECK(inset.marginLeft + insetBody.x == 12 && insetBody.width == 1256);
  }
  {
    using pollen::desktop::config::resolveForOutput;
    ShellConfig shell;
    BarConfig bar;
    bar.position = "bottom";
    bar.marginEnds = LengthSpec::fromPixels(1000);
    WaylandOutput output;
    output.logicalWidth = 1920;
    output.logicalHeight = 1080;
    const auto narrow = computeBarSurfaceSpec(resolveForOutput(bar, shell, output));
    TEST_CHECK(narrow.marginLeft == 940 && narrow.marginRight == 940);
    output.logicalWidth = 2560;
    TEST_CHECK(resolveForOutput(bar, shell, output).marginEnds.px() == 1000);

    output.connectorName = "DP-2";
    auto& monitor = bar.monitorOverrides.emplace_back();
    monitor.match = output.connectorName;
    monitor.position = "left";
    const auto vertical = computeBarSurfaceSpec(resolveForOutput(bar, shell, output));
    TEST_CHECK(vertical.marginTop == 529 && vertical.marginBottom == 529);
    monitor.marginEnds = LengthSpec::fromPercent(10);
    TEST_CHECK(resolveForOutput(bar, shell, output).marginEnds.px() == 108);
    monitor.marginEnds = LengthSpec::fromPixels(-1);
    TEST_CHECK(resolveForOutput(bar, shell, output).marginEnds.px() == 0);

    // The outline adds to the thickness, on the screen side only while the bar floats clear of the frame.
    shell.material.outlineWidth = 2.5F;
    shell.screenFrame.thickness = 8;
    bar.monitorOverrides.clear();
    bar.marginEdge = 8;
    TEST_CHECK(computeBarSurfaceSpec(resolveForOutput(bar, shell, output)).exclusiveZone == 34 + 3);
    bar.marginEdge = 9;
    const auto floating = resolveForOutput(bar, shell, output);
    TEST_CHECK(floating.thickness == 34 && computeBarSurfaceSpec(floating).surfaceHeight == 34 + 6);
  }

  writeFile(
      configHome / "pollen" / "02-material.toml",
      "[shell.material]\nbackground_opacity = 0.61\ncompositor_blur = false\nshadow = false\n"
      "outline = \"primary\"\noutline_width = 1.5\n"
  );
  config.forceReload();
  {
    TEST_CHECK(config.lastChange().shell && !config.lastChange().bars);
    const auto& material = config.config().shell.material;
    TEST_NEAR(material.backgroundOpacity, 0.61, 0.0001);
    TEST_CHECK(!material.compositorBlur && !material.shadow);
    TEST_CHECK(material.outline == colorSpecFromRole(ColorRole::Primary) && material.outlineWidth == 1.5F);
    const auto dump = config.configDumpJson();
    const auto& bar = dump.at("effective").at("bar").at("default");
    for (const auto* key :
         {"background_opacity", "compositor_blur", "shadow", "border", "border_width", "frame_thickness"}) {
      TEST_CHECK(!bar.contains(key) && !bar.at("monitor").at("desk").contains(key));
    }
  }

  // The Settings client exercises edits to the built-in layout, not the explicit geometry fixture.
  TEST_CHECK(std::filesystem::remove(configHome / "pollen" / "01-bars.toml"));
  TEST_CHECK(std::filesystem::remove(configHome / "pollen" / "02-material.toml"));
  config.forceReload();
  TEST_CHECK(config.config().shell.screenFrame == ShellConfig::ScreenFrameConfig{});
  TEST_CHECK(config.config().shell.material == ShellConfig::MaterialConfig{});

  IpcService commands;
  config.registerIpc(commands);
  std::atomic<int> pluginQueries{0};
  commands.bind(cli::msg::pluginList, [&](const IpcService::Args&) -> IpcService::Result {
    ++pluginQueries;
    return json::array(
        {{{"id", "a/on"}, {"enabled", true}},
         {{"id", "a/off"}, {"enabled", false}},
         {{"id", "a/b\nbad"}, {"enabled", true}},
         {{"id", "a/bad"}, {"enabled", "false"}},
         {{"id", 1}, {"enabled", false}}}
    );
  });
  pollen::desktop::theme::GtkThemeSync gtk(config);
  commands.bindRequest(ipc::cmd::gtkThemes, [&gtk](const json&) -> IpcService::Result { return json(gtk.catalog()); });
  commands.bindRequest(ipc::cmd::palettes, [](const json&) -> IpcService::Result {
    return json::array({{{"id", "Pollen"}, {"name", "Pollen"}, {"source", "builtin"}}});
  });
  commands.bindRequest(ipc::cmd::templates, [](const json&) -> IpcService::Result {
    return json::array({{{"id", "gtk3"}, {"name", "GTK 3"}, {"category", "system"}}});
  });
  commands.bindRequest(ipc::cmd::identifyDisplays, [](const json& request) -> IpcService::Result {
    return request.at(ipc::displayConnectors) == json::array({"HDMI-A-1", "DP-2", "DP-1"});
  });

  // Reject malformed requests before they can mutate the overrides.
  TEST_CHECK(!commands.dispatch({{"cmd", "config-overrides"}, {"unset_all", "true"}}));
  TEST_CHECK(!commands.dispatch({{"cmd", "config-set"}, {"args", {"theme.mode", 1}}}));
  TEST_CHECK(!commands.dispatch({{"cmd", "config-set"}, {"args", "theme.mode 'light'"}}));
  TEST_CHECK(!commands.dispatch({{"cmd", "config-set"}, {"args", {"theme.mode", "'light'"}}, {"cwd", "relative"}}));
  TEST_CHECK(!commands.dispatch({{"cmd", "config-reload"}, {"args", {"extra"}}}));
  TEST_CHECK(!commands.dispatch({{"cmd", "action"}, {"command", "config-reload"}}));

  // Widget gestures and socket calls must preserve literal text, not evaluate it twice.
  auto binding = pollen::desktop::bar::parseWidgetAction(R"(config-set theme.mode "'light'")");
  TEST_CHECK(binding);
  pollen::desktop::bar::WidgetActionDispatcher gestures;
  gestures.setIpcService(&commands);
  TEST_CHECK(gestures.run(*binding, {}));
  TEST_CHECK(commands.dispatch({{"cmd", "config-get"}, {"args", {"theme.mode"}}}) == json("light"));
  TEST_CHECK(!pollen::desktop::bar::parseWidgetAction("config-set theme.mode 'unterminated"));
  TEST_CHECK(config.applyOverridesJson(nullptr, nullptr, true));

  constexpr std::string_view captureArgs[] = {"--directory", "My shots", "--filename-pattern", "", "--quality=100",
                                              "Display",     "One"};
  const auto parsed = cli::parseArgs(cli::msg::screenshotOutput, captureArgs);
  TEST_CHECK(parsed && parsed->joinedRemaining == "Display One");
  auto options = screenshot::ipc::parseOptions(*parsed, {}, tmp.path.native());
  TEST_CHECK(options && options->delivery.directory == tmp.path / "My shots");
  TEST_CHECK(options->delivery.filenamePattern.empty() && options->delivery.quality == 100);
  constexpr std::string_view conflict[] = {"--show-cursor", "--no-show-cursor"};
  auto flags = cli::parseArgs(cli::msg::screenshotRegion, conflict);
  TEST_CHECK(flags && !screenshot::ipc::parseOptions(*flags, {}, std::nullopt));
  constexpr std::string_view badQuality[] = {"--quality", "101"};
  flags = cli::parseArgs(cli::msg::screenshotRegion, badQuality);
  TEST_CHECK(flags && !screenshot::ipc::parseOptions(*flags, {}, std::nullopt));

  constexpr std::string_view notice[] = {"--urgency", "critical", "--", "{not json}", "--help", "two  words"};
  auto notification = cli::parseArgs(cli::msg::notificationShow, notice);
  TEST_CHECK(notification && notification->value("--urgency") == "critical");
  TEST_CHECK(notification->positionals.at(0) == "{not json}" && notification->joinedRemaining == "--help two  words");
  constexpr std::string_view missingValue[] = {"--urgency"};
  TEST_CHECK(!cli::parseArgs(cli::msg::notificationShow, missingValue));
  TEST_CHECK(!cli::parseArgs(cli::msg::colorSchemeSet, {}));
  constexpr std::string_view schemeArgs[] = {"builtin", "Rosé Pine"};
  const auto scheme = cli::parseArgs(cli::msg::colorSchemeSet, schemeArgs);
  TEST_CHECK(scheme && scheme->positionals.at(1) == "Rosé Pine");
  constexpr std::string_view image[] = {"My wallpaper.png"};
  const auto wallpaper = cli::parseArgs(cli::msg::wallpaperSet, image);
  TEST_CHECK(wallpaper && wallpaper->positionals.at(0) == image[0]);

  DesktopIpcServer server(socketPath, commands);
  config.addReloadCallback([&] { server.configChanged(); }, "ipc");

  // Refuse to overwrite an existing regular file (sentinel must survive).
  const auto sentinelPath = tmp.path / "sentinel.txt";
  writeFile(sentinelPath, "keep-me\n");
  DesktopIpcServer sentinelServer(sentinelPath.string(), commands);
  TEST_CHECK(!sentinelServer.start().has_value());
  TEST_CHECK(std::filesystem::exists(sentinelPath));
  TEST_CHECK(readFile(sentinelPath) == "keep-me\n");

  auto started = server.start();
  TEST_CHECK(started.has_value());

  // Refuse to steal or unlink a live socket owned by another server instance.
  DesktopIpcServer duplicateServer(socketPath, commands);
  TEST_CHECK(!duplicateServer.start().has_value());
  TEST_CHECK(std::filesystem::exists(socketPath));

  ipc_test::runWithCalendarAccounts(config, commands, server, tmp.path, [&] {
    checkClients(argc, argv, tmp, pluginQueries, socketPath, overridesPath);
  });
  server.stop();
  return 0;
}

static void checkClients(
    int argc, char** argv, const TempDir& tmp, const std::atomic<int>& pluginQueries, const std::string& socketPath,
    const std::filesystem::path& overridesPath
) {
  ipc::Subscription events;
  events.start(socketPath);
  auto nextChange = [&] {
    pollfd fd{events.fd(), POLLIN, 0};
    TEST_CHECK(poll(&fd, 1, 1000) == 1);
    return events.drain();
  };
  TEST_CHECK(nextChange().config && events.connected());
  TEST_CHECK(ipc::configReload(socketPath, soon()));
  TEST_CHECK(nextChange().config && events.connected());

  // 0. A stalled client that never sends a newline must not stall a normal query.
  const int stalledFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  TEST_CHECK(stalledFd >= 0);
  sockaddr_un stalledAddr{.sun_family = AF_UNIX};
  std::memcpy(stalledAddr.sun_path, socketPath.data(), socketPath.size());
  TEST_CHECK(::connect(stalledFd, reinterpret_cast<sockaddr*>(&stalledAddr), sizeof(stalledAddr)) == 0);
  const auto fastStart = std::chrono::steady_clock::now();

  // 1. Dump returns base, empty overrides, effective, and overrides_path.
  auto dump = ipc::configDump(socketPath, soon());
  TEST_CHECK(dump.has_value());
  const auto fastElapsed = std::chrono::steady_clock::now() - fastStart;
  TEST_CHECK(fastElapsed < std::chrono::milliseconds(250));
  ::close(stalledFd);
  TEST_CHECK(dump->at("overrides_path") == overridesPath.string());
  TEST_CHECK(dump->at("effective")["theme"]["mode"] == "dark");
  TEST_CHECK(dump->at("overrides").empty());

  // Preserve the order supplied by Settings, even when it differs from connector name order.
  const std::vector<std::string> connectors{"HDMI-A-1", "DP-2", "DP-1"};
  const auto identified = ipc::identifyDisplays(socketPath, connectors, soon());
  TEST_CHECK(identified && *identified == true);

  const auto& inherited = dump->at("effective").at("control_center");
  json layout = {
      {"control_center.home_left", json::array({"volume", "test/missing:counter"})},
      {"control_center.home_right", json::array()}
  };
  const auto moved = ipc::configOverrides(socketPath, layout, nullptr, false, soon());
  TEST_CHECK(
      moved && moved->at("effective").at("control_center").at("home_left") == layout.at("control_center.home_left")
  );
  TEST_CHECK(moved->at("effective").at("control_center").at("home_right") == json::array());
  const auto savedLayout = readFile(overridesPath);
  layout["control_center.home_left"] = json::array({"clock"});
  layout["control_center.home_right"] = json::array({"clock"});
  TEST_CHECK(!ipc::configOverrides(socketPath, layout, nullptr, false, soon()));
  TEST_CHECK(readFile(overridesPath) == savedLayout);
  const auto reset = ipc::configOverrides(
      socketPath, nullptr, json::array({"control_center.home_left", "control_center.home_right"}), false, soon()
  );
  TEST_CHECK(reset && reset->at("effective").at("control_center") == inherited);

  // 2. Table keys merge; arrays replace as a unit; persisted to $XDG_STATE_HOME/pollen/pollen.toml.
  auto updated = ipc::configOverrides(
      socketPath, json{{"theme.mode", "light"}, {"theme.templates.builtin_ids", json::array({"umbriel"})}}, json(),
      false, soon()
  );
  TEST_CHECK(updated.has_value());
  TEST_CHECK(updated->at("effective")["theme"]["mode"] == "light");
  TEST_CHECK(updated->at("effective")["theme"]["builtin"] == "Pollen");
  TEST_CHECK(updated->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"umbriel"}));
  TEST_CHECK(std::filesystem::exists(overridesPath));
  const auto savedBeforeInvalid = readFile(overridesPath);

  // 3. Invalid batch is rejected and leaves pollen.toml byte-identical.
  auto invalid = ipc::configOverrides(socketPath, json{{"theme.mode", "purple"}}, json(), false, soon());
  TEST_CHECK(!invalid.has_value());
  TEST_CHECK(readFile(overridesPath) == savedBeforeInvalid);

  // 4. Reload re-reads from disk and keeps valid override.
  auto reloaded = ipc::configReload(socketPath, soon());
  TEST_CHECK(reloaded.has_value());
  TEST_CHECK(reloaded->at("effective")["theme"]["mode"] == "light");

  // 5. Unset restores base value while preserving sibling overrides.
  auto unset = ipc::configOverrides(socketPath, json(), json::array({"theme.mode"}), false, soon());
  TEST_CHECK(unset.has_value());
  TEST_CHECK(unset->at("effective")["theme"]["mode"] == "dark");
  TEST_CHECK(!unset->at("overrides")["theme"].contains("mode"));
  TEST_CHECK(unset->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"umbriel"}));

  // An override can hide a bad value in the config file. Removing it uncovers that value, which must not count as a new
  // problem, or the setting could never be reset.
  {
    const auto broken = tmp.path / "config" / "pollen" / "99-broken.toml";
    writeFile(broken, "[bar.default]\nauto_hide = false\n[weather]\nunit = \"kelvin\"\n");
    TEST_CHECK(ipc::configReload(socketPath, soon()));
    const auto set = [&](const char* mode) {
      return ipc::configOverrides(
          socketPath, json{{"bar.default.auto_hide", mode}, {"weather.unit", "imperial"}}, json(), false, soon()
      );
    };
    TEST_CHECK(set("on") && set("smart"));
    const auto off =
        ipc::configOverrides(socketPath, json(), json::array({"bar.default.auto_hide", "weather.unit"}), false, soon());
    TEST_CHECK(off && off->at("effective").at("bar").at("default").at("auto_hide") == "off");
    TEST_CHECK(off->at("effective").at("weather").at("unit") == "metric" && !off->at("overrides").contains("weather"));
    TEST_CHECK(!set("sideways"));
    // Writing the very value that is wrong in the file is still a mistake, with and without an override over it.
    const auto writeBad = [&] {
      return ipc::configOverrides(socketPath, json{{"bar.default.auto_hide", false}}, json(), false, soon());
    };
    TEST_CHECK(!writeBad());
    TEST_CHECK(set("smart") && !writeBad());
    TEST_CHECK(
        ipc::configOverrides(socketPath, json(), json::array({"bar.default.auto_hide", "weather.unit"}), false, soon())
    );
    std::filesystem::remove(broken);
    TEST_CHECK(ipc::configReload(socketPath, soon()));
  }

  // An override that changes nothing is dropped, so Settings has nothing left to reset.
  TEST_CHECK(ipc::configOverrides(socketPath, json{{"theme.mode", "light"}}, json(), false, soon()));
  auto redundant = ipc::configOverrides(
      socketPath, json{{"theme.mode", "dark"}, {"shell.launcher.compact", false}, {"shell.icon_theme", ""}}, json(),
      false, soon()
  );
  TEST_CHECK(redundant && !redundant->at("overrides").contains("shell"));
  TEST_CHECK(!redundant->at("overrides").at("theme").contains("mode"));
  // Saving a font size shares it with other apps, even at the default.
  const auto fontSize = dump->at("effective").at("shell").at("font").at("size");
  redundant = ipc::configOverrides(socketPath, json{{"shell.font.size", fontSize}}, json(), false, soon());
  TEST_CHECK(redundant && redundant->at("overrides").at("shell").at("font").at("size") == fontSize);
  // The same actions in the same order still keep a custom command.
  auto actions = dump->at("effective").at("shell").at("session").at("actions");
  actions.front()["command"] = "custom-lock";
  redundant = ipc::configOverrides(socketPath, json{{"shell.session.actions", actions}}, json(), false, soon());
  TEST_CHECK(
      redundant
      && redundant->at("overrides").at("shell").at("session").at("actions").front().at("command") == "custom-lock"
  );

  // 6. unset_all clears remaining array override and restores base array.
  auto cleared = ipc::configOverrides(socketPath, json(), json(), true, soon());
  TEST_CHECK(cleared.has_value());
  TEST_CHECK(cleared->at("overrides").empty());
  TEST_CHECK(cleared->at("effective")["theme"]["templates"]["builtin_ids"] == json::array({"gtk3", "qt"}));

  // 7. A CLI override survives reload and Settings can reset it. Failed mutations leave the file intact.
  const auto run = [&](std::string_view name, std::initializer_list<std::string_view> args) {
    return ipc::command(socketPath, name, std::span(args), tmp.path.native(), soon());
  };
  const auto saved = run("config-set", {"theme.mode", "'light'"});
  TEST_CHECK(saved && saved->is_null());
  TEST_CHECK(run("config-reload", {}));
  TEST_CHECK(run("config-get", {"theme.mode"}) == json("light"));
  TEST_CHECK(run("config-get", {"theme.templates.builtin_ids"}) == json::array({"gtk3", "qt"}));
  TEST_CHECK(run("config-set", {"theme.mode", "'dark'"}));
  TEST_CHECK(ipc::configDump(socketPath, soon())->at("overrides").empty());
  TEST_CHECK(run("config-set", {"theme.mode", "'light'"}));
  const auto before = readFile(overridesPath);
  TEST_CHECK(!run("config-set", {"theme.mode", "'purple'"}));
  TEST_CHECK(!run("config-set", {"theme.mode", "'dark'\ntheme.builtin = 'Ayu'"}));
  TEST_CHECK(!run("config-set", {"theme.mode = 'dark'\ntheme.builtin", "'Ayu'"}));
  TEST_CHECK(!run("config-set", {"theme.mode"}));
  TEST_CHECK(!run("config-get", {"theme.missing"}));
  TEST_CHECK(readFile(overridesPath) == before);
  TEST_CHECK(ipc::configOverrides(socketPath, nullptr, json::array({"theme.mode"}), false, soon()));
  TEST_CHECK(run("config-get", {"theme.mode"}) == json("dark"));

  TEST_CHECK(argc >= 2);
  checkCompletions(argv[1], socketPath, pluginQueries);
  TEST_CHECK(ipc::iconTheme(socketPath, soon()) == json("Test-gtk4"));
  TEST_CHECK(run("config-set", {"shell.icon_theme", "'Papirus'"}));
  TEST_CHECK(ipc::iconTheme(socketPath, soon()) == json("Papirus"));
  TEST_CHECK(ipc::configOverrides(socketPath, nullptr, json::array({"shell.icon_theme"}), false, soon()));

  TEST_CHECK(ipc::iconTheme(socketPath, soon()) == json("Test-gtk4"));

  if (argc == 3) {
    auto dir = tmp.path.string();
    char* args[] = {argv[2], dir.data(), nullptr};
    pid_t child;
    TEST_CHECK(posix_spawn(&child, argv[2], nullptr, nullptr, args, environ) == 0);
    int status;
    TEST_CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
  }
}
