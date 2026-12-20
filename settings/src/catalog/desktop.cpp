#include "catalog/setting_fields.h"

#include <filesystem>
#include <glib.h>
#include <tuple>

namespace pollen {
  const std::map<std::string, std::string>& soundThemes() {
    static const auto themes = [] {
      std::map<std::string, std::string> names;
      auto scan = [&](const std::filesystem::path& data) {
        const auto root = data / "sounds";
        auto* dir = g_dir_open(root.c_str(), 0, nullptr);
        if (!dir) {
          return;
        }
        while (const char* id = g_dir_read_name(dir)) {
          const auto index = root / id / "index.theme";
          auto* file = g_key_file_new();
          if (g_key_file_load_from_file(file, index.c_str(), G_KEY_FILE_NONE, nullptr)
              && g_key_file_has_group(file, "Sound Theme")
              && !g_key_file_get_boolean(file, "Sound Theme", "Hidden", nullptr)) {
            auto* name = g_key_file_get_locale_string(file, "Sound Theme", "Name", nullptr, nullptr);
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
      names.try_emplace("freedesktop", "freedesktop");
      return names;
    }();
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
          .desktopToken("Follow apps", "follow")
          .desktopToken("Dark", "dark")
          .desktopToken("Light", "light")
          .desktopToken("Automatic", "auto");
      theme.text("community_palette", "Oxocarbon").showWhen("theme.source", std::string("Community"));
      theme.text("custom_palette").withPath(PathKind::Palette).showWhen("theme.source", std::string("Custom"));
      theme.select("wallpaper_scheme", {"Content", "Tonal spot", "Fruit salad", "Rainbow", "Monochrome"})
          .showWhen("theme.source", std::string("From wallpaper"))
          .desktopToken("Content", "m3-content")
          .desktopToken("Tonal spot", "m3-tonal-spot")
          .desktopToken("Fruit salad", "m3-fruit-salad")
          .desktopToken("Rainbow", "m3-rainbow")
          .desktopToken("Monochrome", "m3-monochrome");
      theme.segments("terminal_colors", {"Palette", "Standard"}, 0)
          .showWhen("theme.source", std::string("From wallpaper"))
          .desktopToken("Palette", "palette")
          .desktopToken("Standard", "standard");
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
        background.checks("transition", transitions, transitions);
        Section grid{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "desktop-widgets", "widget-grid",
            lock ? "lockscreen_widgets.grid." : "desktop_widgets.grid."
        };
        if (!lock) {
          grid.flag("visible", true).desktopSync();
          grid.number("cell_size", 16, 1, 128, " px").desktopSync();
          grid.number("major_interval", 4, 1, 32, {}).desktopSync();
        } else {
          grid.flag("visible", true);
          grid.number("cell_size", 16, 1, 128, " px");
          grid.number("major_interval", 4, 1, 32, {});
        }
      }
    }

    void panels(std::vector<Setting>& out) {
      Section backdrop{out, desktop, "panels", "backdrop", "backdrop."};
      backdrop.flag("enabled");
      backdrop.percent("tint_intensity", 30).showWhen("backdrop.enabled");
      backdrop.percent("blur_intensity", 50).showWhen("backdrop.enabled");
      for (const auto& [key, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"control_center", "control-center"},
               {"launcher", "launcher"},
               {"session", "session-menu"},
               {"clipboard", "clipboard"},
               {"wallpaper", "wallpaper-picker"},
               {"polkit", "authentication"}
           }) {
        Section panel{out, desktop, "panels", label, "shell.panel."};
        const bool attached = key == "control_center" || key == "session";
        panel.segments(key + "_placement", {"Floating", "Attached"}, attached ? 1 : 0);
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
      Section center{out, desktop, "panels", "control-center", "control_center."};
      center.slider("width", 700, 600, 1200, 10, " px").desktopSync();
      for (const auto* key : {"sidebar", "sidebar_section"}) {
        center.segments(key, {"Icons only", "Icons and labels", "Hidden"}, 2)
            .desktopToken("Icons only", "compact")
            .desktopToken("Icons and labels", "full")
            .desktopToken("Hidden", "none");
      }
      const StringList shortcuts{"Wi-Fi", "Bluetooth", "Notifications", "Night light", "Keep awake"};
      auto choices = shortcuts;
      choices.emplace_back("Power profile");
      center.items("shortcuts", shortcuts, std::move(choices));
      center.checks("hidden_tabs", {}, {"Audio", "Network", "Bluetooth", "Media", "Calendar"}).invert();
      center.flag("calendar.show_events_card", true).desktopSync();
      center.flag("media.show_visualizer", true).desktopSync();
      center.group = "home";
      center.flag("show_shortcut_labels").desktopSync();
      center.flag("show_session_button", true).desktopSync();
      center.flag("show_avatar_border", true).desktopSync();
      Section launcher{out, desktop, "launcher", "launcher", "shell.launcher."};
      launcher.slider("width", 760, 560, 1100, 10, " px").desktopSync();
      launcher.segments("search_position", {"Bottom", "Top"})
          .desktopToken("Bottom", "bottom")
          .desktopToken("Top", "top");
      launcher.items("panels.ignored", {"polkit", "setup-wizard", "test", "launcher"}, {});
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
      Section notification{out, desktop, "notifications", "toasts", "notification."};
      notification.slider("width", 360, 240, 500, 10, " px").desktopSync();
      Section shot{out, desktop, "screenshots", "save-images", "shell.screenshot."};
      shot.select("format", {"PNG", "JPEG", "WebP", "JPEG XL"})
          .desktopToken("PNG", "png")
          .desktopToken("JPEG", "jpeg")
          .desktopToken("WebP", "webp")
          .desktopToken("JPEG XL", "jxl");
      shot.select("region_modifier", {"None", "Super", "Ctrl", "Alt", "Shift", "Space"})
          .desktopToken("None", "none")
          .desktopToken("Super", "super")
          .desktopToken("Ctrl", "ctrl")
          .desktopToken("Alt", "alt")
          .desktopToken("Shift", "shift")
          .desktopToken("Space", "space");
      Section audio{out, desktop, "sound", "desktop-sounds", "audio."};
      StringList themes{"freedesktop"};
      for (const auto& [id, name] : soundThemes()) {
        if (id != "freedesktop") {
          themes.push_back(id);
        }
      }
      audio.select("sound_theme", std::move(themes))
          .labels(ChoiceSource::SoundThemes)
          .showWhen("audio.enable_sounds")
          .desktopSync();
      audio.select("spectrum_frame_rate", {"30", "60", "100", "120", "144", "165", "240"}, 1)
          .labels(ChoiceSource::FrameRates)
          .desktopStringInt();
      audio.items("application_volume_sinks", {}, {});
      Section brightness{out, desktop, "nightlight", "brightness", "brightness."};
      brightness.items("ignore_mmids", {}, {});
      // TODO: fake data. Sample plugin sources and plugins; read them from pollen-desktop's plugin runtime.
      Section plugins{out, desktop, "plugin-sources", "sources-updates", "plugins."};
      plugins.select("auto_update", {"All sources", "Official only", "Off"});
      plugins.items("source", {"Official", "Community"});
      plugins.page = "plugins";
      plugins.group = "enabled-plugins";
      plugins.checks("enabled", {}, {"Timer", "Notes", "World Clock", "Kaomoji", "Lyrics"});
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
      idle.number("lock-and-suspend.timeout", 15, 1, 120, " min").showWhen("idle.behavior.lock-and-suspend.enabled");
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
        monitor.slider(key + "_poll_seconds", seconds, 0, 120, 1, " s").desktopSync();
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
        monitor.slider(key + "_activity_threshold", active, 0, temp ? 150 : 100, 1, temp ? " °C" : "%")
            .pair("system.monitor." + key + "_critical_threshold")
            .desktopSync();
        monitor.slider(key + "_critical_threshold", critical, 0, temp ? 150 : 100, 1, temp ? " °C" : "%").desktopSync();
      }
      monitor.group = "monitoring";
      monitor.text("cpu_temp_sensor_path").desktopSync();
    }
  } // namespace

  void addDesktopSettings(std::vector<Setting>& out) {
    appearance(out);
    panels(out);
    session(out);
  }
} // namespace pollen
