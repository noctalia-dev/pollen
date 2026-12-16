#include "setting_fields.h"

#include <tuple>

namespace pollen {
  namespace {
    using namespace fields;
    constexpr auto desktop = Owner::Shell;

    void appearance(std::vector<Setting>& out) {
      // The account supplies the initial values. Only the local preview is editable.
      Section profile{out, Owner::Service, "profile", "Personal details", "profile."};
      profile.text("display_name", "Display name", "The name shown beside your picture.");
      profile.select(
          "portrait", "Avatar", "Choose an illustration or use your own photo.",
          {"Initials", "Pollen", "Mountains", "Moon", "Cat", "Photo"}
      );
      Section theme{out, desktop, "appearance", "Color & style", "theme."};
      theme.select(
          "shell_mode", "Desktop color mode", "Choose a separate style for the bar and panels.",
          {"Follow apps", "Dark", "Light", "Automatic"}
      );
      theme.text("community_palette", "Community palette", "Name of a community palette.", "Oxocarbon");
      theme.text("custom_palette", "Palette file", "Path to your own color palette.");
      theme.select(
          "wallpaper_scheme", "Color extraction", "Choose how wallpaper colors are combined.",
          {"Content", "Tonal spot", "Fruit salad", "Rainbow", "Monochrome"}
      );
      theme.select(
          "terminal_colors", "Terminal colors", "Choose the source of the terminal’s ANSI colors.",
          {"Palette", "Standard"}, 0
      );
      theme.title = "App integration";
      theme.items(
          "templates.builtin_ids", "Built-in templates", "Select the app templates used with your palette.", {}, {}
      );
      theme.items(
          "templates.community_ids", "Community templates", "Community templates to include in theme changes.", {}, {}
      );
      const StringList transitions{"Fade",   "Wipe",  "Disc",    "Stripes", "Zoom", "Honeycomb",
                                   "Vortex", "Pixel", "Diamond", "Golden",  "Melt", "CRT"};
      for (const bool lock : {false, true}) {
        Section background{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "wallpaper", "Transitions",
            lock ? "lockscreen." : "wallpaper."
        };
        background.items(
            "transition", "Transition effects", "Choose the effects to cycle through.", transitions, transitions
        );
        Section grid{
            out, lock ? Owner::Greeter : desktop, lock ? "login" : "desktop-widgets", "Widget grid",
            lock ? "lockscreen_widgets.grid." : "desktop_widgets.grid."
        };
        grid.flag("visible", "Show grid", "Display guides when positioning widgets.", true);
        grid.number("cell_size", "Grid spacing", "Distance between snap points.", 16, 1, 128, " px");
        grid.number("major_interval", "Major lines", "Number of cells between heavier lines.", 4, 1, 32, {});
      }
    }

    void panels(std::vector<Setting>& out) {
      Section backdrop{out, desktop, "floating-panels", "Backdrop", "backdrop."};
      backdrop.flag("enabled", "Shade the desktop", "Draw a backdrop when a panel opens.");
      backdrop.percent("tint_intensity", "Tint strength", "Darken the area around the panel.", 30);
      backdrop.percent("blur_intensity", "Blur strength", "Soften windows behind the panel.", 50);
      for (const auto& [key, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"control_center", "Control center"},
               {"launcher", "Launcher"},
               {"session", "Session menu"},
               {"clipboard", "Clipboard"},
               {"wallpaper", "Wallpaper picker"},
               {"polkit", "Authentication"}
           }) {
        Section panel{out, desktop, "floating-panels", label, "shell.panel."};
        const bool attached = key == "control_center" || key == "session";
        panel.select(key + "_placement", "Placement", "", {"Floating", "Attached"}, attached ? 1 : 0);
        panel.select(
            key + "_position", "Position", "",
            {"Automatic", "Center", "Top left", "Top center", "Top right", "Bottom left", "Bottom center",
             "Bottom right"},
            attached ? 0 : 1
        );
        if (key != "polkit") {
          panel.flag(
              "open_near_click_" + key, "Open near the pointer", "Position the panel near the click that opened it."
          );
        }
      }
      Section center{out, desktop, "control-center", "Control center", "control_center."};
      center.number("width", "Panel width", "", 700, 600, 1200, " px");
      center.select(
          "sidebar", "Sidebar", "Choose how tabs appear on the home screen.",
          {"Icons only", "Icons and labels", "Hidden"}
      );
      center.select(
          "sidebar_section", "Opening a tab directly", "Choose how tabs appear when you open a specific section.",
          {"Icons only", "Icons and labels", "Hidden"}
      );
      const StringList tabs{"Wi-Fi", "Bluetooth", "Keep awake", "Night light", "Notifications", "Power profile"};
      center.items("shortcuts", "Quick controls", "Drag to rearrange the controls on the home screen.", tabs, tabs);
      center.items(
          "hidden_tabs", "Hidden tabs", "Hide sections you rarely use.", {},
          {"Audio", "Network", "Bluetooth", "Media", "Calendar"}
      );
      center.flag("calendar.show_events_card", "Calendar events", "Show upcoming events on the calendar tab.", true);
      center.flag("media.show_visualizer", "Audio visualizer", "Animate a spectrum while music plays.", true);
      Section launcher{out, desktop, "desktop", "Launcher", "shell.launcher."};
      launcher.number("width", "Launcher width", "", 760, 560, 1100, " px");
      launcher.select(
          "search_position", "Search field", "Position the toolbar in the full launcher.", {"Bottom", "Top"}
      );
      launcher.items(
          "panels.ignored", "Hidden panels", "Exclude these panels from launcher results.",
          {"polkit", "setup-wizard", "test", "launcher"}, {}
      );
      const StringList paste{"Automatic", "Off", "Ctrl+V", "Ctrl+Shift+V", "Shift+Insert"};
      launcher.select("auto_paste", "Paste results", "Paste text copied from the calculator or emoji picker.", paste);
      Section clipboard{out, desktop, "clipboard", "Clipboard", "shell."};
      clipboard.select(
          "clipboard_auto_paste", "Paste on selection", "Choose the shortcut sent to the focused app.", paste
      );
      Section notification{out, desktop, "notifications", "Toasts", "notification."};
      notification.number("width", "Notification width", "", 360, 240, 500, " px");
      Section shot{out, desktop, "screenshots", "Save images", "shell.screenshot."};
      shot.select(
          "format", "File format", "Choose how screenshots are saved to disk.", {"PNG", "JPEG", "WebP", "JPEG XL"}
      );
      shot.select(
          "region_modifier", "Adjust selection", "Hold this key while dragging to move or resize the selected area.",
          {"None", "Super", "Ctrl", "Alt", "Shift", "Space"}
      );
      Section audio{out, desktop, "sound", "Desktop sounds", "audio."};
      audio.text("sound_theme", "Sound theme", "Name of the desktop sound theme.", "freedesktop");
      audio.number("spectrum_frame_rate", "Visualizer frame rate", "", 60, 30, 240, " fps");
      audio.items(
          "application_volume_sinks", "Audio outputs", "Restrict app volume controls to these outputs.", {}, {}
      );
      Section brightness{out, desktop, "nightlight", "Brightness", "brightness."};
      brightness.items(
          "ignore_mmids", "Ignore displays", "Skip the listed monitor identifiers for brightness control.", {}, {}
      );
      Section plugins{out, desktop, "plugins", "Sources & updates", "plugins."};
      plugins.select(
          "auto_update", "Automatic updates", "Choose which plugin sources to refresh in the background.",
          {"All sources", "Official only", "Off"}
      );
      plugins.items(
          "source", "Plugin sources", "Use the built-in catalogs or add a source to the preview.",
          {"Official", "Community"}
      );
      plugins.title = "Enabled plugins";
      plugins.items(
          "enabled", "Desktop plugins",
          "Choose from the sample catalog. Adding a plugin here does not install or run code.", {},
          {"Timer", "Notes", "World Clock", "Kaomoji", "Lyrics"}
      );
    }

    void session(std::vector<Setting>& out) {
      Section start{out, Owner::Compositor, "startup", "When you sign in", "general."};
      start.items(
          "autostart", "Startup commands", "Start these apps in order. Commands are only listed in this preview.", {}
      );
      Section lid{out, Owner::Compositor, "startup", "Laptop lid", "events."};
      lid.text("lid_close", "When closed", "Action to take when you close the lid.");
      lid.text("lid_open", "When opened", "Action to take when you reopen the lid.");
      Section session{out, desktop, "power", "Session panel", "shell.session."};
      const StringList actions{"Lock", "Log out", "Lock and suspend", "Restart", "Shut down"};
      session.items(
          "actions", "Session actions", "Choose the actions to show and drag to reorder them.", actions,
          {"Lock", "Log out", "Lock and suspend", "Restart", "Shut down", "Suspend", "Hibernate"}
      );
      Section idle{out, desktop, "power", "When idle", "idle.behavior."};
      idle.flag("lock-and-suspend.enabled", "Lock and suspend", "Suspend the computer after locking the screen.");
      idle.number(
          "lock-and-suspend.timeout", "Suspend after", "Minutes of inactivity before suspending.", 15, 1, 120, " min"
      );
      for (const auto& [name, title] : std::initializer_list<std::pair<std::string, std::string>>{
               {"lock", "Lock screen"}, {"screen-off", "Screen off"}, {"lock-and-suspend", "Lock and suspend"}
           }) {
        Section behavior{out, desktop, "power", title, "idle.behavior." + name + "."};
        behavior.number(
            "locked_timeout", "When already locked", "Use a separate delay while the screen is locked.", 0, 0, 86400,
            " s"
        );
        behavior.text("command", "Custom command", "Command for the idle action. This preview never runs it.");
        behavior.text("resume_command", "Resume command", "Command for when you return.");
      }
      Section hooks{out, desktop, "startup", "Event commands", "hooks."};
      for (const auto& [event, title] : std::initializer_list<std::pair<std::string, std::string>>{
               {"started", "Desktop starts"},
               {"logging_out", "Logging out"},
               {"session_locked", "Screen locks"},
               {"session_unlocked", "Screen unlocks"},
               {"shutting_down", "Shutting down"},
               {"rebooting", "Restarting"},
               {"wallpaper_changed", "Wallpaper changes"},
               {"colors_changed", "Colors change"},
               {"theme_mode_changed", "Color mode changes"},
               {"power_profile_changed", "Power profile changes"},
               {"battery_charging", "Battery charges"},
               {"battery_discharging", "Battery discharges"},
               {"battery_plugged", "Charger connects"},
               {"battery_percentage_changed", "Battery level changes"},
               {"bluetooth_enabled", "Bluetooth turns on"},
               {"bluetooth_disabled", "Bluetooth turns off"},
               {"wifi_enabled", "Wi-Fi turns on"},
               {"wifi_disabled", "Wi-Fi turns off"}
           }) {
        hooks.text(event, title, "");
      }
      Section monitor{out, desktop, "monitor", "Refresh intervals", "system.monitor."};
      for (const auto& [key, label, seconds] : std::initializer_list<std::tuple<std::string, std::string, int>>{
               {"cpu", "Processor", 2},
               {"gpu", "Graphics", 5},
               {"disk", "Storage", 10},
               {"memory", "Memory", 2},
               {"network", "Network", 3}
           }) {
        monitor.number(key + "_poll_seconds", label, "", seconds, 1, 60, " s");
      }
      for (const auto& [key, label, active, critical] :
           std::initializer_list<std::tuple<std::string, std::string, int, int>>{
               {"cpu_usage", "CPU usage", 50, 90},
               {"gpu_usage", "GPU usage", 50, 90},
               {"gpu_vram", "Graphics memory", 50, 90},
               {"ram_pct", "Memory", 60, 90},
               {"swap_pct", "Swap", 20, 80},
               {"disk_used_pct", "Disk usage", 80, 95},
               {"disk_free_pct", "Free space", 80, 95},
               {"cpu_temp", "CPU temperature", 60, 85},
               {"gpu_temp", "GPU temperature", 60, 85}
           }) {
        monitor.title = label;
        const bool temp = key.ends_with("_temp");
        monitor.number(
            key + "_activity_threshold", "Activity threshold", "", active, 0, temp ? 150 : 100, temp ? " °C" : "%"
        );
        monitor.number(
            key + "_critical_threshold", "Critical threshold", "", critical, 0, temp ? 150 : 100, temp ? " °C" : "%"
        );
      }
      monitor.title = "Monitoring";
      monitor.text("cpu_temp_sensor_path", "Temperature sensor", "Path to the CPU temperature sensor.");
    }
  } // namespace

  void addDesktopSettings(std::vector<Setting>& out) {
    appearance(out);
    panels(out);
    session(out);
  }
} // namespace pollen
