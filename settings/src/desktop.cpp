#include "setting_fields.h"

#include <tuple>

namespace pollen {
  namespace {
    using namespace fields;
    constexpr auto desktop = Owner::Shell;

    void appearance(std::vector<Setting>& out) {
      // The account supplies the initial values. Only the local preview is editable.
      Section profile{out, Owner::Service, "profile", "personal-details", "profile."};
      profile.text("display_name");
      profile.select("portrait", {"Initials", "Pollen", "Mountains", "Moon", "Cat", "Photo"});
      Section theme{out, desktop, "appearance", "color-style", "theme."};
      theme.select("shell_mode", {"Follow apps", "Dark", "Light", "Automatic"});
      theme.text("community_palette", "Oxocarbon");
      theme.text("custom_palette");
      theme.select("wallpaper_scheme", {"Content", "Tonal spot", "Fruit salad", "Rainbow", "Monochrome"});
      theme.select("terminal_colors", {"Palette", "Standard"}, 0);
      theme.group = "app-integration";
      theme.items("templates.builtin_ids", {}, {});
      theme.items("templates.community_ids", {}, {});
      const StringList transitions{"Fade",   "Wipe",  "Disc",    "Stripes", "Zoom", "Honeycomb",
                                   "Vortex", "Pixel", "Diamond", "Golden",  "Melt", "CRT"};
      for (const bool lock : {false, true}) {
        Section background{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "wallpaper", "transitions",
            lock ? "lockscreen." : "wallpaper."
        };
        background.items("transition", transitions, transitions);
        Section grid{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "desktop-widgets", "widget-grid",
            lock ? "lockscreen_widgets.grid." : "desktop_widgets.grid."
        };
        grid.flag("visible", true);
        grid.number("cell_size", 16, 1, 128, " px");
        grid.number("major_interval", 4, 1, 32, {});
      }
    }

    void panels(std::vector<Setting>& out) {
      Section backdrop{out, desktop, "floating-panels", "backdrop", "backdrop."};
      backdrop.flag("enabled");
      backdrop.percent("tint_intensity", 30);
      backdrop.percent("blur_intensity", 50);
      for (const auto& [key, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"control_center", "control-center"},
               {"launcher", "launcher"},
               {"session", "session-menu"},
               {"clipboard", "clipboard"},
               {"wallpaper", "wallpaper-picker"},
               {"polkit", "authentication"}
           }) {
        Section panel{out, desktop, "floating-panels", label, "shell.panel."};
        const bool attached = key == "control_center" || key == "session";
        panel.select(key + "_placement", {"Floating", "Attached"}, attached ? 1 : 0);
        panel.select(
            key + "_position",
            {"Automatic", "Center", "Top left", "Top center", "Top right", "Bottom left", "Bottom center",
             "Bottom right"},
            attached ? 0 : 1
        );
        if (key != "polkit") {
          panel.flag("open_near_click_" + key);
        }
      }
      Section center{out, desktop, "control-center", "control-center", "control_center."};
      center.number("width", 700, 600, 1200, " px");
      center.select("sidebar", {"Icons only", "Icons and labels", "Hidden"});
      center.select("sidebar_section", {"Icons only", "Icons and labels", "Hidden"});
      const StringList tabs{"Wi-Fi", "Bluetooth", "Keep awake", "Night light", "Notifications", "Power profile"};
      center.items("shortcuts", tabs, tabs);
      center.items("hidden_tabs", {}, {"Audio", "Network", "Bluetooth", "Media", "Calendar"});
      center.flag("calendar.show_events_card", true);
      center.flag("media.show_visualizer", true);
      Section launcher{out, desktop, "desktop", "launcher", "shell.launcher."};
      launcher.number("width", 760, 560, 1100, " px");
      launcher.select("search_position", {"Bottom", "Top"});
      launcher.items("panels.ignored", {"polkit", "setup-wizard", "test", "launcher"}, {});
      const StringList paste{"Automatic", "Off", "Ctrl+V", "Ctrl+Shift+V", "Shift+Insert"};
      launcher.select("auto_paste", paste);
      Section clipboard{out, desktop, "clipboard", "clipboard", "shell."};
      clipboard.select("clipboard_auto_paste", paste);
      Section notification{out, desktop, "notifications", "toasts", "notification."};
      notification.number("width", 360, 240, 500, " px");
      Section shot{out, desktop, "screenshots", "save-images", "shell.screenshot."};
      shot.select("format", {"PNG", "JPEG", "WebP", "JPEG XL"});
      shot.select("region_modifier", {"None", "Super", "Ctrl", "Alt", "Shift", "Space"});
      Section audio{out, desktop, "sound", "desktop-sounds", "audio."};
      audio.text("sound_theme", "freedesktop");
      audio.number("spectrum_frame_rate", 60, 30, 240, " fps");
      audio.items("application_volume_sinks", {}, {});
      Section brightness{out, desktop, "nightlight", "brightness", "brightness."};
      brightness.items("ignore_mmids", {}, {});
      Section plugins{out, desktop, "plugins", "sources-updates", "plugins."};
      plugins.select("auto_update", {"All sources", "Official only", "Off"});
      plugins.items("source", {"Official", "Community"});
      plugins.group = "enabled-plugins";
      plugins.items("enabled", {}, {"Timer", "Notes", "World Clock", "Kaomoji", "Lyrics"});
    }

    void session(std::vector<Setting>& out) {
      Section start{out, Owner::Compositor, "startup", "when-you-sign-in", "general."};
      start.items("autostart", {});
      Section lid{out, Owner::Compositor, "startup", "laptop-lid", "events."};
      lid.text("lid_close");
      lid.text("lid_open");
      Section session{out, desktop, "power", "session-panel", "shell.session."};
      const StringList actions{"Lock", "Log out", "Lock and suspend", "Restart", "Shut down"};
      session.items(
          "actions", actions, {"Lock", "Log out", "Lock and suspend", "Restart", "Shut down", "Suspend", "Hibernate"}
      );
      Section idle{out, desktop, "power", "when-idle", "idle.behavior."};
      idle.flag("lock-and-suspend.enabled");
      idle.number("lock-and-suspend.timeout", 15, 1, 120, " min");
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
        hooks.text(event);
      }
      Section monitor{out, desktop, "monitor", "refresh-intervals", "system.monitor."};
      for (const auto& [key, seconds] : std::initializer_list<std::pair<std::string, int>>{
               {"cpu", 2}, {"gpu", 5}, {"disk", 10}, {"memory", 2}, {"network", 3}
           }) {
        monitor.number(key + "_poll_seconds", seconds, 1, 60, " s");
      }
      for (const auto& [key, label, active, critical] :
           std::initializer_list<std::tuple<std::string, std::string, int, int>>{
               {"cpu_usage", "cpu-usage", 50, 90},
               {"gpu_usage", "gpu-usage", 50, 90},
               {"gpu_vram", "graphics-memory", 50, 90},
               {"ram_pct", "memory", 60, 90},
               {"swap_pct", "swap", 20, 80},
               {"disk_used_pct", "disk-usage", 80, 95},
               {"disk_free_pct", "free-space", 80, 95},
               {"cpu_temp", "cpu-temperature", 60, 85},
               {"gpu_temp", "gpu-temperature", 60, 85}
           }) {
        monitor.group = label;
        const bool temp = key.ends_with("_temp");
        monitor.number(key + "_activity_threshold", active, 0, temp ? 150 : 100, temp ? " °C" : "%");
        monitor.number(key + "_critical_threshold", critical, 0, temp ? 150 : 100, temp ? " °C" : "%");
      }
      monitor.group = "monitoring";
      monitor.text("cpu_temp_sensor_path");
    }
  } // namespace

  void addDesktopSettings(std::vector<Setting>& out) {
    appearance(out);
    panels(out);
    session(out);
  }
} // namespace pollen
