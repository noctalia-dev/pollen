#include "catalog/setting_fields.h"
#include "pollen-desktop-ipc/launcher.h"
#include "pollen-desktop-ipc/scheme.h"
#include "pollen-desktop-ipc/screenshot.h"

#include <filesystem>
#include <glib.h>
#include <tuple>

namespace pollen {
  namespace {
    // Theme directories with an index.theme under each XDG data dir, by id, labeled with their Name.
    // `requiredKey` skips themes without it, such as cursor-only icon themes, which list no Directories.
    std::map<std::string, std::string>
    installedThemes(const char* subdir, const char* group, const char* requiredKey = nullptr) {
      std::map<std::string, std::string> names;
      auto scan = [&](const std::filesystem::path& data) {
        const auto root = data / subdir;
        auto* dir = g_dir_open(root.c_str(), 0, nullptr);
        if (!dir) {
          return;
        }
        while (const char* id = g_dir_read_name(dir)) {
          const auto index = root / id / "index.theme";
          auto* file = g_key_file_new();
          if (g_key_file_load_from_file(file, index.c_str(), G_KEY_FILE_NONE, nullptr)
              && g_key_file_has_group(file, group)
              && !g_key_file_get_boolean(file, group, "Hidden", nullptr)
              && (!requiredKey || g_key_file_has_key(file, group, requiredKey, nullptr))) {
            auto* name = g_key_file_get_locale_string(file, group, "Name", nullptr, nullptr);
            names.try_emplace(id, name ? name : id);
            g_free(name);
          }
          g_key_file_free(file);
        }
        g_dir_close(dir);
      };
      scan(g_get_user_data_dir());
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        scan(*dir);
      }
      return names;
    }
  } // namespace

  const std::map<std::string, std::string>& soundThemes() {
    static const auto themes = [] {
      auto names = installedThemes("sounds", "Sound Theme");
      names.try_emplace("freedesktop", "freedesktop");
      return names;
    }();
    return themes;
  }

  const std::map<std::string, std::string>& iconThemes() {
    static const auto themes = installedThemes("icons", "Icon Theme", "Directories");
    return themes;
  }

  namespace {
    using namespace fields;
    constexpr auto desktop = Owner::Shell;

    void appearance(std::vector<Setting>& out) {
      // The account supplies the initial values. Only the local preview is editable.
      Section profile{out, Owner::Service, "profile", "personal-details", "profile."};
      profile.text("display_name").effect(Effect::Chrome | Effect::Preview);
      // TODO: fake data. Sample portrait names; decide which pictures ship with Pollen.
      profile.select("portrait", {"Initials", "Pollen", "Mountains", "Moon", "Cat", "Photo"}).effect(Effect::Chrome);
      Section theme{out, desktop, "appearance", "color-style", "theme."};
      theme.segments("shell_mode", {"Follow apps", "Dark", "Light", "Automatic"})
          .effect(Effect::Theme)
          .desktopToken("Follow apps", "follow")
          .desktopToken("Dark", "dark")
          .desktopToken("Light", "light")
          .desktopToken("Automatic", "auto");
      Section templates{out, desktop, "templates", "builtin-templates", "theme.templates."};
      templates.flag("enable_builtin_templates", true);
      templates.checks("builtin_ids", {}, {}).showWhen("theme.templates.enable_builtin_templates");
      templates.group = "community-templates";
      templates.flag("enable_community_templates", true);
      templates.checks("community_ids", {}, {}).showWhen("theme.templates.enable_community_templates");
      const StringList transitions{"Fade",   "Wipe",  "Disc",    "Stripes", "Zoom", "Honeycomb",
                                   "Vortex", "Pixel", "Diamond", "Golden",  "Melt", "CRT"};
      for (const bool lock : {false, true}) {
        Section background{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "wallpaper", "transitions",
            lock ? "lockscreen." : "wallpaper."
        };
        background.checks("transition", transitions, transitions);
        Section grid{
            out,
            desktop,
            lock ? "login" : "desktop-widgets",
            "widget-grid",
            lock ? "lockscreen_widgets.grid." : "desktop_widgets.grid.",
            Storage::Desktop
        };
        grid.flag("visible", true);
        grid.number("cell_size", 16, 8, 256, " px");
        grid.number("major_interval", 4, 1, 16, {});
      }
    }

    void launcherSettings(std::vector<Setting>& out) {
      Section launcher{out, desktop, "launcher", "launcher", "shell.launcher."};
      launcher.segments("layout", enumChoices(pollen::desktop::ipc::kLauncherLayouts));
      launcher.select("default_view", enumChoices(pollen::desktop::ipc::kLauncherDefaultViews))
          .showWhen("shell.launcher.layout", std::string("full"));
      launcher.flag("categories", true).showWhen("shell.launcher.layout", std::string("simple"));
      launcher.slider("width", 760, 560, 1100, 10, " px").showUnless("shell.launcher.layout", std::string("simple"));
      launcher.segments("search_position", {"Bottom", "Top"})
          .showWhen("shell.launcher.layout", std::string("full"))
          .desktopToken("Bottom", "bottom")
          .desktopToken("Top", "top");
      launcher.items("panels.ignored", {"polkit", "launcher"}, {});
      const StringList paste{"Automatic", "Off", "Ctrl+V", "Ctrl+Shift+V", "Shift+Insert"};
      launcher.select("auto_paste", paste)
          .desktopToken("Automatic", "auto")
          .desktopToken("Off", "off")
          .desktopToken("Ctrl+V", "ctrl_v")
          .desktopToken("Ctrl+Shift+V", "ctrl_shift_v")
          .desktopToken("Shift+Insert", "shift_insert");
      Section clipboard{out, desktop, "clipboard", "clipboard", "shell."};
      clipboard.select("clipboard_auto_paste", paste)
          .showWhen("shell.clipboard_enabled")
          .desktopToken("Automatic", "auto")
          .desktopToken("Off", "off")
          .desktopToken("Ctrl+V", "ctrl_v")
          .desktopToken("Ctrl+Shift+V", "ctrl_shift_v")
          .desktopToken("Shift+Insert", "shift_insert");
    }

    void panels(std::vector<Setting>& out) {
      Section backdrop{out, desktop, "panels", "backdrop", "backdrop."};
      backdrop.flag("enabled");
      backdrop.percent("tint_intensity", 30).showWhen("backdrop.enabled").desktopPercent();
      backdrop.percent("blur_intensity", 50).showWhen("backdrop.enabled").desktopPercent();
      for (const auto& [key, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"control_center", "control-center"},
               {"launcher", "launcher"},
               {"session", "session-menu"},
               {"clipboard", "clipboard"},
               {"wallpaper", "wallpaper-picker"}
           }) {
        Section panel{out, desktop, "panels", label, "shell.panel."};
        const bool attached = key == "control_center" || key == "session" || key == "wallpaper";
        panel.segments(key + "_placement", {"Floating", "Attached"}, attached ? 1 : 0).desktopChoices();
        panel
            .select(
                key + "_position",
                {"Automatic", "Center", "Top left", "Top center", "Top right", "Center left", "Center right",
                 "Bottom left", "Bottom center", "Bottom right"},
                attached ? 0 : 1
            )
            .desktopChoices()
            .desktopToken("Automatic", "auto");
        panel.flag("open_near_click_" + key);
      }
      Section center{out, desktop, "panels", "control-center", "control_center."};
      center.slider("width", 700, 600, 1200, 10, " px");
      for (const auto* key : {"sidebar", "sidebar_section"}) {
        center.segments(key, {"Icons only", "Icons and labels", "Hidden"}, 2)
            .desktopToken("Icons only", "compact")
            .desktopToken("Icons and labels", "full")
            .desktopToken("Hidden", "none");
      }
      const StringList shortcuts{"Wi-Fi", "Bluetooth", "Notifications", "Night light", "Keep awake"};
      auto choices = shortcuts;
      choices.append_range(
          StringList{
              "Power profile", "Dark mode", "Audio", "Mute microphone", "Media", "Weather", "System", "Keyboard layout",
              "Wallpaper", "Session", "Clipboard"
          }
      );
      center.items("shortcuts", shortcuts, std::move(choices))
          .desktopToken("Wi-Fi", "wifi")
          .desktopToken("Notifications", "notification")
          .desktopToken("Night light", "nightlight")
          .desktopToken("Keep awake", "caffeine")
          .desktopToken("Mute microphone", "mic_mute");
      center
          .checks(
              "hidden_tabs", {},
              {"Audio", "Network", "Bluetooth", "Media", "Calendar", "Monitor", "Notifications", "Power", "System",
               "Wallpaper", "Weather"}
          )
          .invert();
      center.flag("calendar.show_events_card", true);
      center.flag("media.show_visualizer", true);
      center.group = "home";
      center.flag("show_shortcut_labels", true);
      center.flag("show_session_button", true);
      center.flag("show_avatar_border", true);
      Section notification{out, desktop, "notifications", "toasts", "notification."};
      notification.slider("width", 360, 240, 500, 10, " px");
      Section shot{out, desktop, "screenshots", "save-images", "shell.screenshot."};
      shot.select("format", {"PNG", "JPEG", "WebP", "JPEG XL"})
          .desktopToken("PNG", "png")
          .desktopToken("JPEG", "jpeg")
          .desktopToken("WebP", "webp")
          .desktopToken("JPEG XL", "jxl");
      Section audio{out, desktop, "sound", "desktop-sounds", "audio."};
      StringList themes{"freedesktop"};
      for (const auto& [id, name] : soundThemes()) {
        if (id != "freedesktop") {
          themes.push_back(id);
        }
      }
      audio.select("sound_theme", std::move(themes)).labels(ChoiceSource::SoundThemes).showWhen("audio.enable_sounds");
      audio.select("spectrum_frame_rate", {"30", "60", "100", "120", "144", "165", "240"}, 1)
          .labels(ChoiceSource::FrameRates)
          .desktopStringInt();
      audio.items("application_volume_sinks", {}, {});
      Section brightness{out, desktop, "nightlight", "brightness", "brightness."};
      brightness.items("ignore_mmids", {}, {});
      Section plugins{out, desktop, "plugin-sources", "sources-updates", "plugins."};
      plugins.select("auto_update", {"All sources", "Official only", "Off"})
          .desktopToken("All sources", "all")
          .desktopToken("Official only", "official")
          .desktopToken("Off", "none");
      plugins.checks("source", {}, {});
      plugins.page = "plugins";
      plugins.group = "enabled-plugins";
      plugins.items("enabled", {});
    }

    void session(std::vector<Setting>& out) {
      Section start{out, Owner::Compositor, "startup", "when-you-sign-in", "general."};
      start.items("autostart", {});
      Section lid{out, Owner::Compositor, "startup", "laptop-lid", "events."};
      lid.text("lid_close");
      lid.text("lid_open");
      Section session{out, desktop, "power", "session-panel", "shell.session."};
      const StringList actions{"Lock", "Log out", "Lock and suspend", "Restart", "Shut down"};
      session
          .items(
              "actions", actions,
              {"Lock", "Log out", "Lock and suspend", "Restart", "Shut down", "Suspend", "Restart to firmware"}
          )
          .desktopToken("Log out", "logout")
          .desktopToken("Restart", "reboot")
          .desktopToken("Restart to firmware", "reboot_uefi")
          .desktopToken("Shut down", "shutdown");
      Section idle{out, desktop, "power", "when-idle", "idle.behavior."};
      idle.flag("lock-and-suspend.enabled");
      idle.number("lock-and-suspend.timeout", 15, 1, 120, " min")
          .showWhen("idle.behavior.lock-and-suspend.enabled")
          .desktopMinutes();
      for (const auto& [name, title] : std::initializer_list<std::pair<std::string, std::string>>{
               {"lock", "lock-screen"}, {"screen-off", "screen-off"}, {"lock-and-suspend", "lock-and-suspend"}
           }) {
        Section behavior{out, desktop, "power", title, "idle.behavior." + name + "."};
        behavior.number("locked_timeout", 0, 0, 86400, " s");
        behavior.text("command");
        behavior.text("resume_command");
      }
      Section hooks{out, desktop, "startup", "event-commands", "hooks."};
      for (const std::string event :
           {"started", "logging_out", "session_locked", "session_unlocked", "shutting_down", "rebooting",
            "wallpaper_changed", "colors_changed", "theme_mode_changed", "power_profile_changed", "battery_charging",
            "battery_discharging", "battery_plugged", "battery_percentage_changed", "bluetooth_enabled",
            "bluetooth_disabled", "wifi_enabled", "wifi_disabled"}) {
        hooks.items(event, {});
      }
      Section monitor{
          out,
          desktop,
          "monitor",
          "refresh-intervals",
          "system.monitor.",
          Storage::Local,
          false,
          {Condition::whenTrue("system.monitor.enabled")}
      };
      for (const auto& [key, seconds] : std::initializer_list<std::pair<std::string, int>>{
               {"cpu", 2}, {"gpu", 5}, {"disk", 10}, {"memory", 2}, {"network", 3}
           }) {
        monitor.slider(key + "_poll_seconds", seconds, 0, 120, 1, " s");
      }
      for (const auto& [key, label, active, critical] :
           std::initializer_list<std::tuple<std::string, std::string, int, int>>{
               {"cpu_usage", "cpu-usage", 50, 90},
               {"gpu_usage", "gpu-usage", 50, 95},
               {"gpu_vram", "graphics-memory", 50, 90},
               {"ram_pct", "memory", 60, 90},
               {"swap_pct", "swap", 20, 80},
               {"disk_used_pct", "disk-usage", 80, 95},
               {"disk_free_pct", "free-space", 80, 95},
               {"disk_used", "disk-used-size", 80, 95},
               {"disk_free", "disk-free-size", 80, 95},
               {"cpu_temp", "cpu-temperature", 60, 85},
               {"gpu_temp", "gpu-temperature", 60, 85}
           }) {
        monitor.group = label;
        const bool temp = key.ends_with("_temp");
        monitor.slider(key + "_activity_threshold", active, 0, temp ? 150 : 100, 1, temp ? " °C" : "%")
            .pair("system.monitor." + key + "_critical_threshold");
        monitor.slider(key + "_critical_threshold", critical, 0, temp ? 150 : 100, 1, temp ? " °C" : "%");
      }
      for (const auto& [key, group, lo, hi, max, unit] :
           std::initializer_list<std::tuple<std::string, std::string, int, int, int, std::string>>{
               {"cpu_freq", "cpu-frequency", 25, 45, 80, " × 0.1 GHz"},
               {"net_rx", "network-receive", 10, 500, 1000, " × 0.1 MiB/s"},
               {"net_tx", "network-send", 10, 500, 1000, " × 0.1 MiB/s"}
           }) {
        monitor.group = group;
        monitor.slider(key + "_activity_threshold", lo, 0, max, 1, unit)
            .pair("system.monitor." + key + "_critical_threshold")
            .desktop.unit = DesktopCodec::Unit::Tenths;
        monitor.slider(key + "_critical_threshold", hi, 0, max, 1, unit).desktop.unit = DesktopCodec::Unit::Tenths;
      }
      monitor.group = "monitoring";
      monitor.text("cpu_temp_sensor_path");
    }
  } // namespace

  void addPaletteSettings(std::vector<Setting>& out) {
    using namespace fields;
    Section theme{out, Owner::Shell, "appearance", "color-style", "theme."};
    theme.segments("mode", {"Dark", "Light", "Automatic"})
        .effect(Effect::Theme)
        .desktopChoices()
        .desktopToken("Automatic", "auto");
    theme.segments("source", {"Built-in", "From wallpaper", "Community", "Custom"})
        .desktopToken("Built-in", "builtin")
        .desktopToken("From wallpaper", "wallpaper")
        .desktopChoices()
        .effect(Effect::Theme)
        .keywords = "theme accent colors scheme";
    theme.select("builtin", {"Pollen"})
        .showWhen("theme.source", std::string("Built-in"))
        .labels(ChoiceSource::Palettes)
        .effect(Effect::Theme);
    theme.text("community_palette", "Oxocarbon")
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("Community"));
    theme.text("custom_palette")
        .effect(Effect::Theme)
        .withPath(PathKind::Palette)
        .showWhen("theme.source", std::string("Custom"));
    StringList schemes;
    for (auto name : pollen::desktop::theme::kSchemeNames) {
      schemes.emplace_back(name);
    }
    theme.select("wallpaper_scheme", std::move(schemes), pollen::desktop::theme::kDefaultSchemeIndex)
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"));
    theme.segments("terminal_colors", {"Palette", "Standard"}, 0)
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"))
        .desktopToken("Palette", "palette")
        .desktopToken("Standard", "standard");
  }

  void addDesktopSettings(std::vector<Setting>& out) {
    using namespace fields;
    launcherSettings(out);
    out.append_range(
        std::vector<Setting>{
            toggle("theme.sync_color_scheme", "appearance", "color-style", O::Shell, true),
            segmented("shell.app_icon_source", "appearance", "interface", O::Shell, {"Desktop", "Window"})
                .desktopChoices(),
            colorPicker("shell.app_icon_color", "appearance", "interface", O::Shell, ""),
            segmented("shell.password_style", "appearance", "interface", O::Shell, {"Dots", "Random icons"})
                .desktopToken("Dots", "default")
                .desktopToken("Random icons", "random"),
            toggle("shell.launch_apps_as_systemd_services", "general", "desktop-preferences", O::Shell, false),
            toggle("shell.disable_mipmaps", "general", "rendering", O::Shell, false),
            toggle("shell.shared_gl_context", "general", "rendering", O::Shell, true),
            toggle("shell.show_close_buttons", "appearance", "interface", O::Shell, true).effect(Effect::Theme),
            choice(
                "shell.icon_theme", "appearance", "interface", O::Shell,
                [] {
                  StringList ids{""};
                  for (const auto& [id, name] : iconThemes()) {
                    ids.push_back(id);
                  }
                  return ids;
                }()
            )
                .labels(ChoiceSource::IconThemes),
            toggle("shell.button_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.input_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.popup_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.card_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.popup_shadows", "appearance", "effects", O::Shell, true).effect(Effect::Theme),
            colorPicker("wallpaper.fill_color", "wallpaper", "wallpaper-details", O::Shell, ""),
            entry("wallpaper.directory", "wallpaper", "wallpaper-details", O::Shell, "").withPath(PathKind::Directory),
            entry("wallpaper.directory_light", "wallpaper", "wallpaper-details", O::Shell, "")
                .withPath(PathKind::Directory),
            entry("wallpaper.directory_dark", "wallpaper", "wallpaper-details", O::Shell, "")
                .withPath(PathKind::Directory),
            toggle("wallpaper.per_monitor_directories", "wallpaper", "wallpaper-details", O::Shell, false),
            range("wallpaper.edge_smoothness", "wallpaper", "wallpaper-details", O::Shell, 30, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("wallpaper.transition_on_startup", "wallpaper", "wallpaper-details", O::Shell, false),
            toggle("wallpaper.sync_transitions", "wallpaper", "wallpaper-details", O::Shell, true),
            toggle("wallpaper.automation.recursive", "wallpaper", "wallpaper-details", O::Shell, false),
            toggle("wallpaper.automation.pause_on_fullscreen", "wallpaper", "wallpaper-details", O::Shell, false),
            toggle("shell.umbriel_audio_provider_enabled", "effects", "compositor-integration", O::Shell, false),
            toggle("shell.umbriel_overview_type_to_launch_enabled", "overview", "launcher", O::Shell, false),
            toggle("shell.umbriel_overview_close_on_launch_enabled", "overview", "launcher", O::Shell, false),
            toggle("shell.screen_corners.enabled", "appearance", "screen-corners", O::Shell, false),
            range("shell.screen_corners.size", "appearance", "screen-corners", O::Shell, 32, 1, 100, 1, ""),
            toggle("shell.launcher.category_icons_only", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.show_navigation_labels", "launcher", "launcher-details", O::Shell, true)
                .showWhen("shell.launcher.layout", std::string("full")),
            toggle("shell.launcher.show_settings_button", "launcher", "launcher-details", O::Shell, true)
                .showUnless("shell.launcher.layout", std::string("simple")),
            toggle("shell.launcher.show_session_button", "launcher", "launcher-details", O::Shell, true)
                .showUnless("shell.launcher.layout", std::string("simple")),
            toggle("shell.launcher.show_icons", "launcher", "launcher-details", O::Shell, true),
            toggle("shell.launcher.colorize_icons", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.show_app_origin_indicator", "launcher", "launcher-details", O::Shell, true),
            toggle("shell.launcher.app_grid", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.compact", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.show_app_actions", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.ignore_mouse", "launcher", "launcher-details", O::Shell, false),
            toggle("shell.launcher.fetch_exchange_rates", "launcher", "launcher-details", O::Shell, true),
            toggle("shell.launcher.track_usage", "launcher", "launcher-details", O::Shell, true),
            toggle("shell.launcher.sort_by_usage", "launcher", "launcher-details", O::Shell, true),
            list("shell.launcher.pinned", "launcher", "launcher-details", O::Shell, {})
                .labels(ChoiceSource::Applications),
            entry("shell.launcher.provider_prefix", "launcher", "launcher-details", O::Shell, "/"),
            toggle("location.auto_locate", "general", "location", O::Shell, false),
            entry("location.address", "general", "location", O::Shell, ""),
            toggle("location.custom_schedule", "general", "location", O::Shell, false),
            entry("location.sunset", "general", "location", O::Shell, ""),
            entry("location.sunrise", "general", "location", O::Shell, ""),
            toggle("weather.enabled", "general", "weather", O::Shell, true),
            toggle("shell.show_location", "general", "weather", O::Shell, true),
            toggle("weather.effects", "general", "weather", O::Shell, true),
            range("weather.refresh_minutes", "general", "weather", O::Shell, 30, 5, 240, 5, " min"),
            toggle("brightness.enable_scheduled_brightness", "nightlight", "brightness", O::Shell, false),
            range("brightness.scheduled_day_brightness", "nightlight", "brightness", O::Shell, 100, 0, 100, 1, "%")
                .desktopPercent(),
            range("brightness.scheduled_night_brightness", "nightlight", "brightness", O::Shell, 50, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("osd.enabled", "notifications", "osd", O::Shell, true),
            segmented("osd.orientation", "notifications", "osd", O::Shell, {"Horizontal", "Vertical"}, 0)
                .desktopChoices(),
            choice(
                "osd.position", "notifications", "osd", O::Shell,
                {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center", "Center Right",
                 "Center Left", "Center"},
                2
            )
                .desktopChoices(),
            choice(
                "osd.position_vertical", "notifications", "osd", O::Shell,
                {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center", "Center Right",
                 "Center Left", "Center"},
                2
            )
                .desktopChoices(),
            range("osd.scale", "notifications", "osd", O::Shell, 100, 50, 250, 5, "%").desktopPercent(),
            stepper("osd.offset_x", "notifications", "osd", O::Shell, 20, 0, 200, 1, "px"),
            stepper("osd.offset_y", "notifications", "osd", O::Shell, 8, 0, 200, 1, "px"),
            range("osd.background_opacity", "notifications", "osd", O::Shell, 97, 0, 100, 1, "%").desktopPercent(),
            toggle("osd.border", "notifications", "osd", O::Shell, true),
            colorPicker("osd.border_color", "notifications", "osd", O::Shell, "outline_variant"),
            range("osd.border_width", "notifications", "osd", O::Shell, 100, 0, 600, 50, " × 0.01 px").desktopPercent(),
            toggle("osd.follow_focused_output", "notifications", "osd", O::Shell, false),
            list("osd.monitors", "notifications", "osd", O::Shell, {}),
            toggle("osd.kinds.volume_output", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.volume_input", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.wifi", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.bluetooth", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.power_profile", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.caffeine", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.nightlight", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.dnd", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.lock_keys", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.keyboard_layout", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.media", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.media_volume", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.privacy", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.keyboard_backlight", "notifications", "kinds", O::Shell, true),
            toggle("osd.kinds.custom", "notifications", "kinds", O::Shell, true),
            toggle("notification.colorize_icons", "notifications", "general", O::Shell, false),
            toggle("notification.show_app_name", "notifications", "general", O::Shell, true),
            toggle("notification.show_actions", "notifications", "general", O::Shell, true),
            toggle("notification.show_progress_bar", "notifications", "general", O::Shell, true),
            toggle("notification.collapse_on_dismiss", "notifications", "general", O::Shell, true),
            segmented("notification.layer", "notifications", "toasts", O::Shell, {"Top", "Overlay"}, 1)
                .desktopChoices(),
            toggle("notification.newest_on_edge", "notifications", "toasts", O::Shell, false),
            range("notification.scale", "notifications", "toasts", O::Shell, 100, 50, 250, 5, "%").desktopPercent(),
            stepper("notification.offset_x", "notifications", "toasts", O::Shell, 20, 0, 200, 1, "px"),
            stepper("notification.offset_y", "notifications", "toasts", O::Shell, 8, 0, 200, 1, "px"),
            stepper("notification.max_visible", "notifications", "toasts", O::Shell, 0, 0, 20, 1, ""),
            range("notification.background_opacity", "notifications", "toasts", O::Shell, 97, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("notification.border", "notifications", "toasts", O::Shell, true),
            colorPicker("notification.border_color", "notifications", "toasts", O::Shell, "outline_variant"),
            range("notification.border_width", "notifications", "toasts", O::Shell, 100, 0, 600, 50, " × 0.01 px")
                .desktopPercent(),
            toggle("notification.follow_focused_output", "notifications", "toasts", O::Shell, false),
            list("notification.monitors", "notifications", "toasts", O::Shell, {}),
            stepper("notification.history_retention_hours", "notifications", "history", O::Shell, 0, 0, 8760, 1, "h"),
            segmented("shell.panel.floating_layer", "panels", "general", O::Shell, {"Top", "Overlay"}, 1)
                .desktopChoices(),
            toggle("shell.panel.borders", "panels", "effects", O::Shell, true),
            colorPicker("shell.panel.border_color", "panels", "effects", O::Shell, "outline_variant"),
            range("shell.panel.border_width", "panels", "effects", O::Shell, 100, 0, 2000, 50, " × 0.01 px")
                .desktopPercent(),
            toggle("shell.panel.shadow", "panels", "effects", O::Shell, true),
            toggle("shell.panel.list_item_background", "panels", "effects", O::Shell, false),
            stepper("shell.panel.floating_offset", "panels", "effects", O::Shell, 8, 0, 100, 1, "px"),
            toggle("shell.panel.wallpaper_show_names", "wallpaper", "wallpaper-picker", O::Shell, true),
            toggle("shell.session.grid", "power", "session-panel", O::Shell, false),
            stepper("shell.session.grid_columns", "power", "session-panel", O::Shell, 3, 1, 5, 1, "")
                .showWhen("shell.session.grid"),
            toggle("shell.session.show_shortcuts", "power", "session-panel", O::Shell, true),
            stepper("idle.pre_action_fade_seconds", "power", "idle", O::Shell, 2, 0, 30, 1, "s"),
            toggle("shell.external_ip_enabled", "privacy", "network", O::Shell, false),
            entry("shell.privacy.mic_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
            entry("shell.privacy.cam_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
            entry("shell.privacy.screen_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
            toggle("lockscreen.enabled", "login", "lock-screen-details", O::Shell, true),
            toggle("lockscreen.dnd", "login", "lock-screen-details", O::Shell, false),
            stepper("lockscreen.grace_period_seconds", "login", "lock-screen-details", O::Shell, 0, 0, 60, 1, "s"),
            list("lockscreen.monitors", "login", "lock-screen-details", O::Shell, {}),
            entry("lockscreen.wallpaper", "login", "lock-screen-details", O::Shell, "").withPath(PathKind::Image),
            range("lockscreen.blur_intensity", "login", "lock-screen-details", O::Shell, 50, 0, 100, 1, "%")
                .desktopPercent(),
            range("lockscreen.tint_intensity", "login", "lock-screen-details", O::Shell, 30, 0, 100, 1, "%")
                .desktopPercent(),
            colorPicker("lockscreen.tint_color", "login", "lock-screen-details", O::Shell, "surface"),
            range(
                "lockscreen.transition_duration", "login", "lock-screen-details", O::Shell, 1500, 100, 30000, 100, " ms"
            ),
            range("lockscreen.edge_smoothness", "login", "lock-screen-details", O::Shell, 30, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("calendar.enabled", "general", "general", O::Shell, false),
            entry("calendar.event_date_format", "general", "general", O::Shell, "%A %e %B"),
            entry("calendar.event_time_format", "general", "general", O::Shell, "%H:%M"),
            toggle("calendar.dedupe_events", "general", "general", O::Shell, false),
            list("calendar.dedupe_ignore_patterns", "general", "general", O::Shell, {}),
            toggle("control_center.calendar.show_events_location", "panels", "control-center", O::Shell, false),
            toggle("control_center.calendar.hide_past_events", "panels", "control-center", O::Shell, false),
            range(
                "control_center.calendar.past_events_threshold_minutes", "panels", "control-center", O::Shell, 30, 0,
                1440, 5, " min"
            ),
            toggle("calendar.reminders.enabled", "general", "calendar-reminders", O::Shell, true),
            toggle("calendar.reminders.use_event_reminders", "general", "calendar-reminders", O::Shell, true),
            range(
                "calendar.reminders.default_lead_minutes", "general", "calendar-reminders", O::Shell, 10, 0, 1440, 5,
                " min"
            ),
            entry("calendar.reminders.all_day_digest_time", "general", "calendar-reminders", O::Shell, "09:00"),
            range("calendar.refresh_minutes", "general", "calendar-accounts", O::Shell, 15, 5, 240, 5, " min"),
            toggle("audio.colorize_icons", "sound", "desktop-sounds", O::Shell, false),
            toggle("audio.enable_volume_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_notification_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_power_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_screenshot_sounds", "sound", "desktop-sounds", O::Shell, true),
            range("brightness.minimum_brightness", "nightlight", "brightness", O::Shell, 0, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("brightness.sync_all_monitors", "nightlight", "brightness", O::Shell, false),
            list("shell.mpris.blacklist", "general", "media", O::Shell, {}),
            entry("shell.avatar_path", "profile", "picture", O::Shell, "")
                .effect(Effect::Chrome | Effect::Avatar)
                .withPath(PathKind::Image, "/var/lib/AccountsService/icons"),
            toggle("shell.circular_avatar", "profile", "picture", O::Shell, true)
                .effect(Effect::Chrome | Effect::Rebuild),
            toggle("shell.settings_expand_all_groups", "general", "desktop-preferences", O::Shell, false)
                .effect(Effect::Rebuild),
            entry("shell.date_format", "general", "desktop-preferences", O::Shell, "%A, %x"),
            entry("shell.launch_apps_custom_command", "general", "desktop-preferences", O::Shell, ""),
            toggle("shell.clipboard_confirm_clear_history", "clipboard", "clipboard", O::Shell, true),
            entry("shell.clipboard_image_action_command", "clipboard", "clipboard", O::Shell, ""),
            toggle("shell.screenshot.freeze_screen", "screenshots", "capture", O::Shell, true),
            toggle("shell.screenshot.confirm_region", "screenshots", "capture-area", O::Shell, false),
            toggle("shell.screenshot.remember_last_region", "screenshots", "capture-area", O::Shell, false),
            choice(
                "shell.screenshot.region_modifier", "screenshots", "capture-area", O::Shell,
                enumChoices(pollen::desktop::ipc::kScreenshotRegionModifiers)
            ),
            range(
                "shell.screenshot.region_border_width", "screenshots", "capture-area", O::Shell, 200, 0, 2000, 50,
                " × 0.01 px"
            )
                .desktopPercent(),
            range("shell.screenshot.region_dim_opacity", "screenshots", "capture-area", O::Shell, 65, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("shell.screenshot.show_region_hint", "screenshots", "capture-area", O::Shell, true),
            toggle("shell.screenshot.show_region_dimensions", "screenshots", "capture-area", O::Shell, true),
            toggle("shell.screenshot.show_cursor", "screenshots", "capture", O::Shell, false),
            toggle("shell.screenshot.annotate", "screenshots", "capture", O::Shell, false),
            toggle("shell.screenshot.skip_annotate_on_copy_save", "screenshots", "capture", O::Shell, false),
            toggle("shell.screenshot.copy_to_clipboard", "screenshots", "capture", O::Shell, true),
            toggle("shell.screenshot.delete_clears_clipboard", "screenshots", "capture", O::Shell, true),
            toggle("shell.screenshot.save_to_file", "screenshots", "capture", O::Shell, true),
            entry("shell.screenshot.directory", "screenshots", "capture", O::Shell, "").withPath(PathKind::Directory),
            entry("shell.screenshot.filename_pattern", "screenshots", "capture", O::Shell, ""),
            toggle("shell.screenshot.append_mode_suffix", "screenshots", "capture", O::Shell, true),
            range("shell.screenshot.quality", "screenshots", "capture", O::Shell, 90, 1, 100, 1, ""),
            toggle("shell.screenshot.pipe_to_command", "screenshots", "capture", O::Shell, false),
            entry("shell.screenshot.pipe_command", "screenshots", "capture", O::Shell, ""),
            range("battery.warning_threshold", "general", "battery", O::Shell, 10, 0, 100, 1, ""),
            toggle("system.monitor.enabled", "monitor", "monitoring", O::Shell, true),
        }
    );
    appearance(out);
    panels(out);
    session(out);
  }
} // namespace pollen
