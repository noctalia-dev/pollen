#include "catalog.h"

#include "core/input/key_chord.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>

namespace pollen {
  namespace {
    using O = Owner;
    Setting toggle(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, bool initial,
        bool advanced = false, std::string keywords = {}
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          std::move(keywords),
          owner,
          Control::Toggle,
          initial,
          advanced,
          {},
          0,
          100,
          1,
          {}
      };
    }
    Setting choice(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
        std::vector<std::string> choices, int initial = 0, bool advanced = false, std::string keywords = {}
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          std::move(keywords),
          owner,
          Control::Choice,
          choices.at(static_cast<std::size_t>(initial)),
          advanced,
          std::move(choices),
          0,
          100,
          1,
          {}
      };
    }
    Setting appDefault(
        std::string id, std::string group, std::string title, std::string desc, std::vector<std::string> candidates,
        std::string keywords = {}
    ) {
      return {
          std::move(id),
          "apps",
          std::move(group),
          std::move(title),
          std::move(desc),
          std::move(keywords),
          O::Service,
          Control::Application,
          candidates.front(),
          false,
          std::move(candidates),
          0,
          100,
          1,
          {}
      };
    }
    Setting range(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial,
        int min, int max, int step, std::string unit = {}, bool advanced = false
    ) {
      Setting s{
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          {},
          owner,
          Control::Range,
          initial,
          advanced,
          {},
          0,
          100,
          1,
          {}
      };
      s.minimum = min;
      s.maximum = max;
      s.step = step;
      s.unit = std::move(unit);
      return s;
    }
    Setting stepper(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial,
        int min, int max, int step, std::string unit = {}, bool advanced = false
    ) {
      auto s = range(
          std::move(id), std::move(page), std::move(group), std::move(title), std::move(desc), owner, initial, min, max,
          step, std::move(unit), advanced
      );
      s.control = Control::Stepper;
      return s;
    }
    Setting length(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial,
        bool advanced = false
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          {},
          owner,
          Control::Length,
          std::to_string(initial) + "px",
          advanced,
          {},
          0,
          4096,
          1,
          {}
      };
    }
    Setting optionalStepper(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int min,
        int max, bool advanced = false
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          {},
          owner,
          Control::OptionalStepper,
          std::optional<int>{},
          advanced,
          {},
          min,
          max,
          1,
          {}
      };
    }
    Setting entry(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
        std::string initial, bool advanced = false
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          {},
          owner,
          Control::Text,
          std::move(initial),
          advanced,
          {},
          0,
          100,
          1,
          {}
      };
    }
    Setting colorPicker(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
        std::string initial, bool advanced = false
    ) {
      auto s = entry(
          std::move(id), std::move(page), std::move(group), std::move(title), std::move(desc), owner,
          std::move(initial), advanced
      );
      s.control = Control::Color;
      return s;
    }
    Setting list(
        std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
        StringList initial, bool advanced = false
    ) {
      return {
          std::move(id),
          std::move(page),
          std::move(group),
          std::move(title),
          std::move(desc),
          {},
          owner,
          Control::List,
          std::move(initial),
          advanced,
          {},
          0,
          100,
          1,
          {}
      };
    }
    std::string lower(std::string_view in) {
      std::string result(in);
      std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
      return result;
    }
  } // namespace

  const std::vector<MockApplication>& applications() {
    static const std::vector<MockApplication> all{
        {"firefox.desktop", "Firefox", "brand-firefox", "Web browser"},
        {"chromium.desktop", "Chromium", "brand-chrome", "Web browser"},
        {"org.gnome.Epiphany.desktop", "GNOME Web", "world", "Web browser"},
        {"thunderbird.desktop", "Thunderbird", "mail", "Email and calendar"},
        {"org.gnome.Evolution.desktop", "Evolution", "mail", "Email and calendar"},
        {"dev.noctalia.Luciole.desktop", "Luciole", "folder", "File manager"},
        {"org.gnome.Nautilus.desktop", "Files", "folder", "File manager"},
        {"thunar.desktop", "Thunar", "folder", "File manager"},
        {"kitty.desktop", "Kitty", "terminal-2", "Terminal emulator"},
        {"foot.desktop", "Foot", "terminal-2", "Terminal emulator"},
        {"Alacritty.desktop", "Alacritty", "terminal-2", "Terminal emulator"},
        {"org.gnome.Console.desktop", "Console", "terminal-2", "Terminal emulator"},
        {"org.gnome.TextEditor.desktop", "Text Editor", "file-text", "Text editor"},
        {"org.kde.kate.desktop", "Kate", "file-code", "Text editor"},
        {"code.desktop", "Visual Studio Code", "brand-vscode", "Code editor"},
        {"org.gnome.Loupe.desktop", "Loupe", "photo", "Image viewer"},
        {"org.kde.gwenview.desktop", "Gwenview", "photo", "Image viewer"},
        {"org.gimp.GIMP.desktop", "GIMP", "photo-edit", "Image editor"},
        {"org.gnome.Evince.desktop", "Document Viewer", "file-type-pdf", "PDF reader"},
        {"org.kde.okular.desktop", "Okular", "file-type-pdf", "Document viewer"},
        {"vlc.desktop", "VLC", "player-play", "Media player"},
        {"mpv.desktop", "mpv", "player-play", "Media player"},
    };
    return all;
  }
  const MockApplication& application(std::string_view id) {
    auto it = std::ranges::find(applications(), id, &MockApplication::id);
    if (it == applications().end()) {
      throw std::out_of_range("Unknown application");
    }
    return *it;
  }

  const std::vector<Domain>& domains() {
    static const std::vector<Domain> all{
        {"personal", "Look & feel", "palette", "Colors, wallpaper and the desktop around your apps."},
        {"workflow", "Windows & spaces", "layout-grid", "Organize windows, spaces and how you move between them."},
        {"input", "Input & shortcuts", "keyboard", "Make your keyboard, mouse and gestures work your way."},
        {"devices", "Displays & sound", "device-desktop", "Arrange screens, tune color, audio and connected devices."},
        {"system", "System & apps", "adjustments-horizontal",
         "Everyday preferences, privacy, power and accessibility."},
    };
    return all;
  }

  const std::vector<Page>& pages() {
    static const std::vector<Page> all{
        {"appearance",
         "personal",
         "Appearance",
         "palette",
         "Choose a color scheme, window style and typography.",
         {"wallpaper", "effects"}},
        {"wallpaper",
         "personal",
         "Wallpaper",
         "photo",
         "Set your desktop background and how it changes.",
         {"appearance", "panels"}},
        {"panels",
         "personal",
         "Bars & widgets",
         "layout-navbar",
         "Manage named bars, monitor overrides and widget sections.",
         {"dock", "desktop"}},
        {"dock",
         "personal",
         "Dock",
         "layout-bottombar",
         "Configure pinned applications, visibility, size and monitor overrides.",
         {"panels", "desktop"}},
        {"desktop-widgets",
         "personal",
         "Desktop widgets",
         "layout-dashboard",
         "Add, position and configure widgets on your desktop.",
         {"panels", "wallpaper"}},
        {"floating-panels",
         "personal",
         "Floating panels",
         "layout-sidebar",
         "Control the appearance and placement of desktop panels.",
         {"panels", "appearance"}},
        {"control-center",
         "personal",
         "Control center",
         "adjustments-horizontal",
         "Choose shortcuts, tabs and the control center presentation.",
         {"floating-panels", "notifications"}},
        {"desktop",
         "personal",
         "Launcher & switcher",
         "apps",
         "Configure the application launcher and window switcher.",
         {"panels", "shortcuts"}},
        {"notifications",
         "personal",
         "Notifications",
         "bell",
         "Decide how alerts and on-screen indicators appear.",
         {"sound", "privacy"}},
        {"login",
         "personal",
         "Lock & login screens",
         "lock",
         "Keep the session and sign-in experience visually connected.",
         {"power", "appearance"}},
        {"layout",
         "workflow",
         "Window layout",
         "layout-grid",
         "Choose how new windows are arranged and sized.",
         {"workspaces", "shortcuts"}},
        {"workspaces",
         "workflow",
         "Workspaces",
         "layers-subtract",
         "Manage virtual desktops, naming and navigation.",
         {"layout", "gestures"}},
        {"rules",
         "workflow",
         "Window rules",
         "list-details",
         "Set exceptions for specific applications and windows.",
         {"layout", "privacy"}},
        {"effects",
         "workflow",
         "Motion & effects",
         "sparkles",
         "Control transitions, blur, shadows and compositor effects.",
         {"appearance", "accessibility"}},
        {"keyboard",
         "input",
         "Keyboard",
         "keyboard",
         "Language, key repeat and keyboard behavior.",
         {"shortcuts", "gestures"}},
        {"pointer",
         "input",
         "Mouse & touchpad",
         "mouse",
         "Pointer speed, scrolling, tapping and focus.",
         {"gestures", "layout"}},
        {"shortcuts",
         "input",
         "Keyboard shortcuts",
         "command",
         "Manage compositor bindings, including custom commands, mouse chords and submaps.",
         {"navigation-keys", "gestures"}},
        {"navigation-keys",
         "input",
         "Desktop navigation keys",
         "arrow-autofit-width",
         "Change keys that navigate and activate controls in desktop panels.",
         {"shortcuts", "keyboard"}},
        {"gestures",
         "input",
         "Gestures & corners",
         "hand-move",
         "Navigate the desktop using swipes and hot corners.",
         {"shortcuts", "workspaces"}},
        {"displays",
         "devices",
         "Displays",
         "device-desktop",
         "Arrange monitors and choose a mode, scale and orientation.",
         {"nightlight", "accessibility"}},
        {"nightlight",
         "devices",
         "Night light & color",
         "sun-moon",
         "Warm the display in the evening and manage brightness.",
         {"displays", "appearance"}},
        {"sound",
         "devices",
         "Sound",
         "volume",
         "Choose playback and recording devices and desktop sounds.",
         {"notifications", "connections"}},
        {"connections",
         "devices",
         "Network & Bluetooth",
         "wifi",
         "Review your wireless connections and paired devices.",
         {"sound", "privacy"}},
        {"power",
         "system",
         "Power & idle",
         "battery-charging",
         "Set what happens when you step away or use battery power.",
         {"login", "nightlight"}},
        {"apps",
         "system",
         "Default apps & files",
         "folder",
         "Choose how to open files and browse folders.",
         {"desktop", "shortcuts"}},
        {"privacy",
         "system",
         "Privacy & permissions",
         "shield-lock",
         "Review clipboard, privacy indicators and portal behavior.",
         {"rules", "notifications"}},
        {"accessibility",
         "system",
         "Accessibility",
         "accessible",
         "Adjust readability, motion and interaction.",
         {"appearance", "effects"}},
        {"general",
         "system",
         "General preferences",
         "settings",
         "Language, calendar, clock and units.",
         {"keyboard", "desktop"}},
    };
    return all;
  }

  const std::vector<Setting>& settings() {
    static const std::vector<Setting> all{
        choice(
            "theme.mode", "appearance", "Color & style", "Color mode",
            "Change the look of the desktop and compatible apps.", O::Shell, {"Dark", "Light", "Automatic"}
        ),
        choice(
            "theme.source", "appearance", "Color & style", "Palette source",
            "Use a built-in, community or wallpaper-derived palette.", O::Shell,
            {"Built-in", "From wallpaper", "Community"}, 0, false, "theme accent colors scheme"
        ),
        choice(
            "theme.builtin", "appearance", "Color & style", "Built-in palette", "Choose the built-in color scheme.",
            O::Shell,
            {"Pollen", "Ayu", "Catppuccin", "Dracula", "Eldritch", "Gruvbox", "Kanagawa", "Noctalia", "Nord",
             "Rosé Pine", "Tokyo-Night"}
        ),
        range(
            "shell.corner_radius_scale", "appearance", "Color & style", "Rounded corners",
            "Shape the panels, menus and controls.", O::Shell, 100, 0, 200, 10, "%"
        ),
        choice(
            "shell.font_family", "appearance", "Typography", "Interface font", "Font used by desktop surfaces.",
            O::Shell, {"System default", "Inter", "Noto Sans", "Sans Serif"}
        ),
        range(
            "accessibility.font_scale", "appearance", "Typography", "Text size",
            "Scale interface text independently of controls.", O::Shell, 100, 75, 175, 5, "%"
        ),
        choice(
            "appearance.title_bar.mode", "appearance", "Window decorations", "Title bars",
            "Follow apps or choose a consistent decoration policy.", O::Compositor,
            {"On", "Negotiated", "Forced", "Off"}, 3
        ),
        choice(
            "appearance.title_bar.button_position", "appearance", "Window decorations", "Window buttons",
            "Place close, maximize and minimize controls.", O::Compositor, {"Right", "Left"}
        ),
        toggle(
            "theme.templates.enable_builtin_templates", "appearance", "App integration",
            "Theme compatible applications", "Apply selected color templates to supported apps.", O::Shell, true, true
        ),
        toggle(
            "theme.pure_black_dark", "appearance", "Color & style", "Pure black surfaces",
            "Anchor dark colors to black on OLED displays.", O::Shell, false, true
        ),

        toggle(
            "wallpaper.enabled", "wallpaper", "Background", "Show wallpaper", "Display a background behind windows.",
            O::Shell, true
        ),
        choice(
            "wallpaper.default.path", "wallpaper", "Background", "Wallpaper",
            "Choose from a few illustrated sample backgrounds.", O::Shell,
            {"Amber dunes", "Verdant hills", "Blue hour", "Solid color"}
        ),
        choice(
            "wallpaper.fill_mode", "wallpaper", "Background", "Image fit", "How the background fills the display.",
            O::Shell, {"Crop", "Fit", "Center", "Stretch", "Repeat", "Span"}
        ),
        toggle(
            "wallpaper.automation.enabled", "wallpaper", "Slideshow", "Change automatically",
            "Rotate backgrounds from your collection.", O::Shell, false
        ),
        stepper(
            "wallpaper.automation.interval_seconds", "wallpaper", "Slideshow", "Change every",
            "Time between automatic wallpaper changes.", O::Shell, 1800, 1, 86400, 1, "s"
        ),
        choice(
            "wallpaper.automation.order", "wallpaper", "Slideshow", "Order",
            "Choose how the next wallpaper is selected.", O::Shell, {"Random", "Alphabetical"}
        ),
        range(
            "wallpaper.transition_duration", "wallpaper", "Transitions", "Transition duration",
            "Time to animate between backgrounds.", O::Shell, 1500, 0, 3000, 100, " ms", true
        ),

#include "surface_settings.inc"

        toggle(
            "desktop_widgets.enabled", "desktop-widgets", "Desktop widgets", "Show desktop widgets",
            "Display clocks and other widgets on the wallpaper.", O::Shell, true
        ),
        choice(
            "shell.launcher.layout", "desktop", "Launcher", "Launcher layout",
            "Choose a full app browser or a compact search panel.", O::Shell, {"Full", "Simple"}
        ),
        choice(
            "shell.launcher.default_view", "desktop", "Launcher", "Start with",
            "The first view shown when opening the launcher.", O::Shell, {"Recent", "Pinned", "All", "Categories"}
        ),
        toggle(
            "shell.launcher.categories", "desktop", "Launcher", "Show category chips",
            "Browse groups of applications in simple layout.", O::Shell, true
        ),
        choice(
            "shell.window_switcher.style", "desktop", "Window switcher", "Switcher style",
            "Choose the Alt+Tab presentation.", O::Shell, {"Carousel", "Compact", "Grid", "Icons"}
        ),
        toggle(
            "shell.window_switcher.mru", "desktop", "Window switcher", "Most recent first",
            "Order windows by last use instead of layout.", O::Shell, false
        ),
        choice(
            "shell.panel.transparency_mode", "floating-panels", "Appearance", "Panel material",
            "Choose the treatment of floating desktop panels.", O::Shell, {"Solid", "Soft", "Glass"}, 0, false
        ),

        toggle(
            "notification.enable_daemon", "notifications", "Alerts", "Enable notification daemon",
            "Receive and display desktop notifications.", O::Shell, true
        ),
        choice(
            "notification.position", "notifications", "Alerts", "Notification position",
            "Choose where notification banners appear.", O::Shell,
            {"Top right", "Top left", "Bottom right", "Bottom left"}
        ),
        toggle(
            "notification.group_by_app", "notifications", "History", "Group notifications by app",
            "Keep related notifications together.", O::Shell, true
        ),
        toggle(
            "notification.keep_dismissed_in_history", "notifications", "History", "Keep dismissed notifications",
            "Retain dismissed banners in notification history.", O::Shell, true
        ),
        toggle(
            "osd.kinds.volume", "notifications", "On-screen feedback", "Volume indicator",
            "Show an indicator when volume changes.", O::Shell, true
        ),
        toggle(
            "osd.kinds.brightness", "notifications", "On-screen feedback", "Brightness indicator",
            "Show an indicator when brightness changes.", O::Shell, true
        ),
        stepper(
            "osd.hide_delay_ms", "notifications", "On-screen feedback", "Indicator duration",
            "How long feedback remains visible.", O::Shell, 1400, 250, 10000, 50, "ms", true
        ),

        toggle(
            "lockscreen.blurred_desktop", "login", "Lock screen", "Blur the desktop",
            "Use a blurred desktop snapshot behind the lock screen.", O::Shell, false
        ),
        toggle(
            "greeter.sync_appearance", "login", "Sign-in screen", "Match desktop appearance",
            "Use the desktop colors and background at sign-in.", O::Greeter, true
        ),
        toggle(
            "appearance.hide_logo", "login", "Sign-in screen", "Hide sign-in logo", "Keep the login screen minimal.",
            O::Greeter, false
        ),
        choice(
            "appearance.password_style", "login", "Sign-in screen", "Password mask",
            "Choose the password field presentation.", O::Greeter, {"Default", "Random"}, 0, true
        ),

        choice(
            "layout.mode", "layout", "Default layout", "Window arrangement",
            "Choose how windows are organized on a workspace.", O::Compositor,
            {"Scrolling", "Dwindle", "Master", "Stacking"}, 0, false, "tiling tiled floating split layout arrangement"
        ),
        range(
            "layout.gap", "layout", "Spacing", "Window gaps", "Space between tiled windows.", O::Compositor, 8, 0, 40,
            2, " px"
        ),
        range(
            "appearance.corner_radius", "layout", "Spacing", "Window corner radius",
            "Round the corners of application windows.", O::Compositor, 10, 0, 100, 2, " px"
        ),
        toggle(
            "input.tiled_edge_resize", "layout", "Interaction", "Resize tiled windows at edges",
            "Drag a window edge without a modifier key.", O::Compositor, false
        ),
        choice(
            "layout.scrolling.center_focused", "layout", "Scrolling layout", "Center focused column",
            "Choose how the scrolling strip follows focus.", O::Compositor, {"On overflow", "Always", "Never"}, 2, true
        ),
        range(
            "layout.scrolling.default_extent_fraction", "layout", "Scrolling layout", "New column width",
            "Initial size relative to the work area.", O::Compositor, 50, 20, 100, 5, "%", true
        ),
        choice(
            "layout.tabs.new_tab_position", "layout", "Tabbed windows", "New tab placement",
            "Place a new tab after the active one or at the end.", O::Compositor, {"After active", "End"}, 1, true
        ),

        choice(
            "output.workspaces", "workspaces", "Per-monitor setup", "Workspace setup",
            "Dynamic grows and shrinks; fixed keeps a count; named assigns names; global holds named workspaces.",
            O::Compositor, {"Dynamic", "Fixed count", "Named", "Global"}
        ),
        stepper(
            "output.min_workspaces", "workspaces", "Per-monitor setup", "Minimum workspaces",
            "Keep at least this many dynamic positions.", O::Compositor, 1, 1, 64, 1
        ),
        stepper(
            "output.workspaces.count", "workspaces", "Per-monitor setup", "Fixed workspace count",
            "Number of workspaces that always exist on this monitor.", O::Compositor, 4, 1, 64, 1
        ),
        list(
            "output.workspaces.names", "workspaces", "Per-monitor setup", "Named workspaces",
            "Names assigned to this monitor, in order.", O::Compositor, {"Web", "Code", "Media"}
        ),
        choice(
            "output.workspace_axis", "workspaces", "Per-monitor setup", "Workspace axis",
            "Choose the direction workspaces are arranged.", O::Compositor, {"Vertical", "Horizontal"}
        ),
        toggle(
            "output.cyclic_workspaces", "workspaces", "Per-monitor setup", "Wrap workspace switching",
            "Switch from last to first workspace and vice versa.", O::Compositor, false
        ),
        toggle(
            "layout.scrolling.center_on_overview_select", "workspaces", "Overview", "Center selected window",
            "Center a window when you select it in the overview.", O::Compositor, false
        ),
        toggle(
            "workspaces.back_and_forth", "workspaces", "Switching", "Switch back to previous workspace",
            "Selecting the current workspace again returns to the last one.", O::Compositor, false
        ),
        toggle(
            "workspaces.empty_above", "workspaces", "Workspace model", "Keep an empty workspace above",
            "Provide an empty space above occupied workspaces.", O::Compositor, false
        ),
        choice(
            "output.layout.mode", "workspaces", "Per-monitor setup", "Default layout",
            "Override the default window layout on this monitor.", O::Compositor,
            {"Inherit default", "Scrolling", "Dwindle", "Master", "Stacking"}
        ),

        toggle(
            "shell.animation.enabled", "effects", "Desktop motion", "Animate desktop panels",
            "Smoothly open and close desktop surfaces.", O::Shell, true
        ),
        toggle(
            "animation.enabled", "effects", "Desktop motion", "Animate windows and workspaces",
            "Animate changes in window geometry and navigation.", O::Compositor, true
        ),
        range(
            "shell.animation.speed", "effects", "Desktop motion", "Panel animation speed",
            "Higher values make transitions quicker.", O::Shell, 100, 50, 200, 10, "%"
        ),
        toggle(
            "appearance.blur.client_requests", "effects", "Visual effects", "Allow app-requested blur",
            "Let compatible applications blur the background.", O::Compositor, true
        ),
        range(
            "appearance.blur.radius", "effects", "Visual effects", "Blur radius", "Strength of compositor blur.",
            O::Compositor, 5, 0, 12, 1, " px"
        ),
        choice(
            "effects.border", "effects", "Visual effects", "Border effect", "Choose a decorative border preset.",
            O::Compositor, {"Off", "Pulse", "Audio"}
        ),
        choice(
            "effects.cursor", "effects", "Visual effects", "Pointer effect", "Choose an optional cursor shader preset.",
            O::Compositor, {"Off", "Trail", "Glow"}
        ),
        toggle(
            "effects.border_unfocused", "effects", "Visual effects", "Effects on unfocused windows",
            "Draw border effects beyond the active window.", O::Compositor, false, true
        ),

        choice(
            "input.keyboard.layout", "keyboard", "Layout", "Keyboard layout", "Choose the primary keymap.",
            O::Compositor, {"English (US)", "German", "French", "English (UK)"}
        ),
        toggle(
            "input.keyboard.numlock_toggle", "keyboard", "Layout", "Num Lock at startup",
            "Enable Num Lock for the first physical keyboard.", O::Compositor, false
        ),
        range(
            "input.keyboard.repeat_delay", "keyboard", "Key repeat", "Repeat delay",
            "Wait before a held key starts repeating.", O::Compositor, 600, 100, 1000, 50, " ms"
        ),
        range(
            "input.keyboard.repeat_rate", "keyboard", "Key repeat", "Repeat rate",
            "Characters per second while holding a key.", O::Compositor, 25, 5, 60, 5, "/s"
        ),
        entry(
            "input.keyboard.options", "keyboard", "Layout", "Additional XKB options",
            "Optional advanced keymap options.", O::Compositor, "", true
        ),

        range(
            "input.mouse.sensitivity", "pointer", "Mouse", "Pointer speed",
            "Change the relative acceleration of the pointer.", O::Compositor, 0, -100, 100, 10, "%"
        ),
        choice(
            "input.mouse.accel_profile", "pointer", "Mouse", "Acceleration profile",
            "Adaptive accelerates with movement; flat stays linear.", O::Compositor, {"Adaptive", "Flat"}
        ),
        toggle(
            "input.mouse.natural_scroll", "pointer", "Mouse", "Natural scrolling",
            "Move content in the direction you scroll.", O::Compositor, false
        ),
        toggle(
            "input.mouse.left_handed", "pointer", "Mouse", "Left-handed mode",
            "Swap primary and secondary mouse buttons.", O::Compositor, false
        ),
        toggle(
            "input.touchpad.tap", "pointer", "Touchpad", "Tap to click",
            "Tap the surface instead of physically pressing it.", O::Compositor, true
        ),
        toggle(
            "input.touchpad.natural_scroll", "pointer", "Touchpad", "Natural scrolling",
            "Content follows finger movement.", O::Compositor, true
        ),
        toggle(
            "input.touchpad.disable_while_typing", "pointer", "Touchpad", "Disable while typing",
            "Avoid accidental pointer movement while typing.", O::Compositor, true
        ),
        choice(
            "input.focus.follows_mouse", "pointer", "Focus", "Focus follows pointer",
            "Choose when pointer movement changes window focus.", O::Compositor, {"Off", "Sloppy", "Always"}
        ),
        toggle(
            "input.focus.hover_raises", "pointer", "Focus", "Raise on hover",
            "Raise a window after it receives pointer focus.", O::Compositor, true, true
        ),
        range(
            "input.focus.hover_raise_delay_ms", "pointer", "Focus", "Raise delay",
            "Wait before raising the hovered window.", O::Compositor, 0, 0, 1500, 50, " ms", true
        ),

        list(
            "keybinds.cancel", "navigation-keys", "Panel navigation", "Cancel or dismiss",
            "Keys used by the desktop shell for this action.", O::Shell, {"Escape"}
        ),
        list(
            "keybinds.category_next", "navigation-keys", "Panel navigation", "Next category",
            "Keys used by the desktop shell for this action.", O::Shell, {"Ctrl+Tab"}
        ),
        list(
            "keybinds.category_previous", "navigation-keys", "Panel navigation", "Previous category",
            "Keys used by the desktop shell for this action.", O::Shell, {"Ctrl+Shift+ISO_Left_Tab"}
        ),
        list(
            "keybinds.copy", "navigation-keys", "Panel navigation", "Copy",
            "Keys used by the desktop shell for this action.", O::Shell, {"Ctrl+c"}
        ),
        list(
            "keybinds.delete", "navigation-keys", "Panel navigation", "Delete",
            "Keys used by the desktop shell for this action.", O::Shell, {"Delete"}
        ),
        list(
            "keybinds.down", "navigation-keys", "Panel navigation", "Move down",
            "Keys used by the desktop shell for this action.", O::Shell, {"Down"}
        ),
        list(
            "keybinds.left", "navigation-keys", "Panel navigation", "Move left",
            "Keys used by the desktop shell for this action.", O::Shell, {"Left"}
        ),
        list(
            "keybinds.right", "navigation-keys", "Panel navigation", "Move right",
            "Keys used by the desktop shell for this action.", O::Shell, {"Right"}
        ),
        list(
            "keybinds.save", "navigation-keys", "Panel navigation", "Save",
            "Keys used by the desktop shell for this action.", O::Shell, {"Ctrl+s"}
        ),
        list(
            "keybinds.select_all", "navigation-keys", "Panel navigation", "Select all",
            "Keys used by the desktop shell for this action.", O::Shell, {"Ctrl+a"}
        ),
        list(
            "keybinds.tab_next", "navigation-keys", "Panel navigation", "Next control",
            "Keys used by the desktop shell for this action.", O::Shell, {"Tab"}
        ),
        list(
            "keybinds.tab_previous", "navigation-keys", "Panel navigation", "Previous control",
            "Keys used by the desktop shell for this action.", O::Shell, {"Shift+ISO_Left_Tab"}
        ),
        list(
            "keybinds.up", "navigation-keys", "Panel navigation", "Move up",
            "Keys used by the desktop shell for this action.", O::Shell, {"Up"}
        ),
        list(
            "keybinds.validate", "navigation-keys", "Panel navigation", "Activate or confirm",
            "Keys used by the desktop shell for this action.", O::Shell, {"Return", "KP_Enter", "space"}
        ),

        choice(
            "input.touchpad.gestures.three_finger.left", "gestures", "Three-finger swipes", "Swipe left",
            "Action when swiping left with three fingers.", O::Compositor,
            {"Workspaces", "Overview", "Window overview", "None"}
        ),
        choice(
            "input.touchpad.gestures.three_finger.right", "gestures", "Three-finger swipes", "Swipe right",
            "Action when swiping right with three fingers.", O::Compositor,
            {"Workspaces", "Overview", "Window overview", "None"}
        ),
        choice(
            "input.touchpad.gestures.four_finger.up", "gestures", "Four-finger swipes", "Swipe up",
            "Open an overview or switch spaces.", O::Compositor, {"Overview", "Window overview", "Workspaces", "None"}
        ),
        choice(
            "input.touchpad.gestures.four_finger.down", "gestures", "Four-finger swipes", "Swipe down",
            "Action when swiping down.", O::Compositor, {"Window overview", "Overview", "Workspaces", "None"}
        ),
        choice(
            "hot_corners.top_left.action", "gestures", "Hot corners", "Top-left corner",
            "Trigger an action at the corner of the desktop.", O::Compositor,
            {"None", "Workspace overview", "Window overview", "Launcher"}
        ),
        choice(
            "hot_corners.bottom_right.action", "gestures", "Hot corners", "Bottom-right corner",
            "Trigger an action at the corner of the desktop.", O::Compositor,
            {"None", "Workspace overview", "Window overview", "Launcher"}
        ),

        toggle(
            "output.enabled", "displays", "Selected display", "Enable display",
            "Include this screen in the desktop arrangement.", O::Compositor, true
        ),
        choice(
            "output.mode", "displays", "Selected display", "Resolution", "Physical pixel dimensions.", O::Compositor,
            {"2560 × 1440", "1920 × 1080", "1280 × 720"}
        ),
        choice(
            "output.refresh", "displays", "Selected display", "Refresh rate", "Number of refreshes per second.",
            O::Compositor, {"144 Hz", "120 Hz", "60 Hz"}
        ),
        choice(
            "output.scale", "displays", "Selected display", "Scale",
            "Adjust the logical size of content on this screen.", O::Compositor,
            {"100%", "125%", "150%", "175%", "200%"}
        ),
        choice(
            "output.transform", "displays", "Selected display", "Orientation",
            "Rotate the display to match its position.", O::Compositor,
            {"Landscape", "Portrait", "Landscape flipped", "Portrait flipped"}
        ),
        choice(
            "output.vrr", "displays", "Display features", "Variable refresh rate",
            "Let compatible monitors adapt their refresh rate.", O::Compositor,
            {"Off", "Fullscreen", "Always", "Any fullscreen"}, 0
        ),
        choice(
            "output.hdr", "displays", "Display features", "High dynamic range (HDR)",
            "Choose HDR behavior for compatible displays.", O::Compositor, {"Auto", "Off", "On", "Fullscreen"}, 1, true,
            "hdr color monitor"
        ),
        choice(
            "output.sdr_gamut", "displays", "Display features", "SDR color gamut",
            "Map standard content into the display gamut.", O::Compositor, {"Native", "sRGB"}, 0, true
        ),

        toggle(
            "nightlight.enabled", "nightlight", "Night light", "Night light", "Reduce blue light at night.", O::Shell,
            false
        ),
        range(
            "nightlight.temperature_night", "nightlight", "Night light", "Night temperature",
            "Lower values appear warmer.", O::Shell, 4000, 2500, 6500, 100, " K"
        ),
        range(
            "nightlight.temperature_day", "nightlight", "Night light", "Day temperature",
            "Color temperature during the day.", O::Shell, 6500, 4000, 7500, 100, " K"
        ),
        toggle(
            "nightlight.force", "nightlight", "Night light", "Always use night temperature",
            "Keep the warmer temperature regardless of time.", O::Shell, false
        ),
        range(
            "brightness.level", "nightlight", "Brightness", "Display brightness", "Simulated brightness level.",
            O::Service, 80, 10, 100, 5, "%"
        ),
        toggle(
            "brightness.enable_ddcutil", "nightlight", "Brightness", "External monitor brightness",
            "Use DDC/CI for compatible external displays.", O::Shell, false, true
        ),

        choice(
            "sound.output", "sound", "Playback", "Output device", "Choose where you hear audio.", O::Service,
            {"Built-in speakers", "USB audio", "Headphones"}
        ),
        range(
            "sound.volume", "sound", "Playback", "Output volume", "Master playback volume.", O::Service, 60, 0, 100, 1,
            "%"
        ),
        choice(
            "sound.input", "sound", "Recording", "Input device", "Choose a microphone.", O::Service,
            {"Built-in microphone", "USB microphone"}
        ),
        range(
            "sound.input_volume", "sound", "Recording", "Input volume", "Microphone gain.", O::Service, 70, 0, 100, 1,
            "%"
        ),
        toggle(
            "audio.enable_sounds", "sound", "Desktop sounds", "Play desktop sounds",
            "Feedback for notifications and system actions.", O::Shell, true
        ),
        range(
            "audio.sound_volume", "sound", "Desktop sounds", "Sound effects volume", "Volume of desktop feedback.",
            O::Shell, 50, 0, 100, 5, "%"
        ),
        toggle(
            "audio.enable_overdrive", "sound", "Playback", "Allow volume over 100%",
            "Make additional gain available when needed.", O::Shell, false, true
        ),

        toggle(
            "network.wifi", "connections", "Wi-Fi", "Wi-Fi", "Enable wireless networking (sample state).", O::Service,
            true
        ),
        choice(
            "network.active", "connections", "Wi-Fi", "Connected network", "Choose a sample wireless network.",
            O::Service, {"Home", "Studio", "Guest"}
        ),
        toggle(
            "bluetooth.enabled", "connections", "Bluetooth", "Bluetooth", "Enable nearby Bluetooth devices.",
            O::Service, true
        ),
        toggle(
            "bluetooth.connect_when_enabled", "connections", "Bluetooth", "Reconnect trusted devices",
            "Reconnect paired devices after startup or resume.", O::Shell, false
        ),
        toggle(
            "bluetooth.connection_notifications", "connections", "Bluetooth", "Connection notifications",
            "Show when devices connect or disconnect.", O::Shell, false
        ),

        choice(
            "power.profile", "power", "Power profile", "Power mode", "Balance performance and battery life.",
            O::Service, {"Balanced", "Power saver", "Performance"}
        ),
        toggle(
            "idle.behavior.lock.enabled", "power", "When idle", "Lock automatically",
            "Lock the session after inactivity.", O::Shell, false
        ),
        range(
            "idle.behavior.lock.timeout", "power", "When idle", "Lock after", "Minutes of inactivity before locking.",
            O::Shell, 10, 1, 60, 1, " min"
        ),
        toggle(
            "idle.behavior.screen-off.enabled", "power", "When idle", "Turn off displays",
            "Save power when you step away.", O::Shell, false
        ),
        range(
            "idle.behavior.screen-off.timeout", "power", "When idle", "Turn off after",
            "Minutes of inactivity before screen-off.", O::Shell, 11, 1, 60, 1, " min"
        ),
        toggle(
            "lockscreen.lock_before_suspend", "power", "Suspend", "Lock before suspend",
            "Protect the session on sleep.", O::Shell, true
        ),

        appDefault(
            "defaults.browser", "Preferred applications", "Web browser", "Open HTTP and HTTPS links.",
            {"firefox.desktop", "chromium.desktop", "org.gnome.Epiphany.desktop"}, "http https web link"
        ),
        appDefault(
            "defaults.email", "Preferred applications", "Email", "Open mailto links.",
            {"thunderbird.desktop", "org.gnome.Evolution.desktop"}, "mailto mail"
        ),
        appDefault(
            "defaults.file_manager", "Preferred applications", "File manager", "Open folders (inode/directory).",
            {"dev.noctalia.Luciole.desktop", "org.gnome.Nautilus.desktop", "thunar.desktop"}, "directory folders"
        ),
        appDefault(
            "defaults.terminal", "Preferred terminal", "Terminal emulator",
            "Preferred terminal for desktop launch actions.",
            {"kitty.desktop", "foot.desktop", "Alacritty.desktop", "org.gnome.Console.desktop"}, "xdg-terminal-exec"
        ),
        appDefault(
            "defaults.text", "File type associations", "Plain text", "text/plain",
            {"org.gnome.TextEditor.desktop", "org.kde.kate.desktop", "code.desktop"}, "text editor"
        ),
        appDefault(
            "defaults.image", "File type associations", "PNG images", "image/png",
            {"org.gnome.Loupe.desktop", "org.kde.gwenview.desktop", "org.gimp.GIMP.desktop"}, "image picture photo png"
        ),
        appDefault(
            "defaults.pdf", "File type associations", "PDF documents", "application/pdf",
            {"org.gnome.Evince.desktop", "org.kde.okular.desktop", "firefox.desktop"}, "document pdf"
        ),
        appDefault(
            "defaults.video", "File type associations", "MP4 video", "video/mp4", {"vlc.desktop", "mpv.desktop"},
            "movie video"
        ),
        choice(
            "files.activation_mode", "apps", "Files & folders", "Open files with",
            "Choose single-click or double-click activation.", O::Files, {"Double click", "Single click"}
        ),
        toggle(
            "files.show_hidden", "apps", "Files & folders", "Show hidden files",
            "Include dotfiles in folder views by default.", O::Files, false
        ),
        toggle(
            "files.confirm_permanent_deletion", "apps", "Files & folders", "Confirm permanent deletion",
            "Ask before deleting files permanently.", O::Files, true
        ),
        toggle(
            "files.always_show_full_path", "apps", "Files & folders", "Always show full folder path",
            "Use the full path in the location bar.", O::Files, false, true
        ),

        toggle(
            "shell.clipboard_enabled", "privacy", "Clipboard", "Clipboard history",
            "Keep recently copied items available.", O::Shell, true
        ),
        range(
            "shell.clipboard_history_max_entries", "privacy", "Clipboard", "History size",
            "Number of recent unpinned items to keep.", O::Shell, 100, 10, 500, 10, " items"
        ),
        toggle(
            "shell.clipboard_keep_from_closed_apps", "privacy", "Clipboard", "Keep items from closed apps",
            "Keep the last copied item after its source app closes.", O::Shell, true, true
        ),
        toggle(
            "shell.telemetry_enabled", "privacy", "Desktop privacy", "Anonymous startup ping",
            "Allow an anonymous startup signal.", O::Shell, false
        ),
        toggle(
            "shell.offline_mode", "privacy", "Desktop privacy", "Offline mode", "Block desktop shell HTTP requests.",
            O::Shell, false
        ),
        toggle(
            "screencast.disable_dynamic_confirmation", "privacy", "Screen sharing", "Skip target-change confirmation",
            "Change an active screencast target without another confirmation.", O::Compositor, false
        ),
        toggle(
            "input.x11_input_allow", "privacy", "Application permissions", "Allow unprompted X11 input",
            "Legacy applications may control desktop input without a prompt.", O::Compositor, false, true
        ),

        range(
            "accessibility.ui_scale", "accessibility", "Readability", "Interface scale",
            "Make desktop controls and surfaces larger.", O::Shell, 100, 75, 175, 5, "%"
        ),
        toggle(
            "accessibility.high_contrast", "accessibility", "Readability", "High contrast",
            "Increase separation of interface elements.", O::Shell, false
        ),
        toggle(
            "accessibility.reduce_motion", "accessibility", "Motion", "Reduce motion",
            "Disable both window and desktop panel animations.", O::Shell, false
        ),
        toggle(
            "shell.readline_shortcuts", "accessibility", "Interaction", "Readline editing shortcuts",
            "Use familiar readline shortcuts in desktop text fields.", O::Shell, false, true
        ),

        choice(
            "shell.lang", "general", "Language & region", "Desktop language", "Language used for desktop surfaces.",
            O::Shell, {"System language", "English", "German", "French"}
        ),
        choice(
            "shell.time_format", "general", "Date & time", "Clock format",
            "Choose how the desktop clock displays time.", O::Shell, {"24-hour", "12-hour"}
        ),
        toggle(
            "control_center.calendar.show_week_numbers", "general", "Date & time", "Show week numbers",
            "Display ISO week numbers in the calendar.", O::Shell, false
        ),
        choice(
            "weather.unit", "general", "Units", "Temperature unit", "Choose the unit used in weather information.",
            O::Shell, {"Celsius", "Fahrenheit"}
        ),
#include "compositor_settings.inc"
#include "shell_settings.inc"
    };
    return all;
  }

  const std::vector<Setting>& widgetSettings() {
    static const std::vector<Setting> all{
        toggle(
            "widget.common.enabled", "widget", "Behavior", "Enabled", "Show this widget in its bar.", O::Shell, true
        ),
        toggle(
            "widget.common.interactive", "widget", "Behavior", "Interactive",
            "Allow pointer interaction with this widget.", O::Shell, true
        ),
        toggle(
            "widget.common.anchor", "widget", "Behavior", "Panel anchor", "Anchor attached panels to this widget.",
            O::Shell, false
        ),
        toggle(
            "widget.common.show_tooltip", "widget", "Behavior", "Show tooltip", "Show information when hovering.",
            O::Shell, true
        ),
        entry(
            "widget.common.custom_label", "widget", "Content", "Custom label", "Override the widget label.", O::Shell,
            ""
        ),
        toggle(
            "widget.common.show_glyph", "widget", "Content", "Show glyph", "Display the widget icon.", O::Shell, true
        ),
        range(
            "widget.common.scale", "widget", "Size & text", "Content scale", "Size relative to the bar.", O::Shell, 100,
            20, 250, 5, "%"
        ),
        range(
            "widget.common.font_scale", "widget", "Size & text", "Font scale", "Scale the widget text.", O::Shell, 100,
            20, 250, 1, "%"
        ),
        entry(
            "widget.common.font_family", "widget", "Size & text", "Font family", "Empty inherits the bar font.",
            O::Shell, ""
        ),
        entry(
            "widget.common.font_weight", "widget", "Size & text", "Font weight", "Empty inherits the bar font weight.",
            O::Shell, ""
        ),
        entry(
            "widget.common.color", "widget", "Colors", "Text color", "Theme color role or hex color; empty inherits.",
            O::Shell, ""
        ),
        entry(
            "widget.common.icon_color", "widget", "Colors", "Icon color",
            "Theme color role or hex color; empty inherits.", O::Shell, ""
        ),
        toggle(
            "widget.common.capsule", "widget", "Capsule", "Capsule", "Draw a capsule behind the widget.", O::Shell,
            false
        ),
        entry(
            "widget.common.capsule_fill", "widget", "Capsule", "Fill color", "Theme color role or hex color.", O::Shell,
            ""
        ),
        entry(
            "widget.common.capsule_border", "widget", "Capsule", "Border color", "Theme color role or hex color.",
            O::Shell, ""
        ),
        entry(
            "widget.common.capsule_foreground", "widget", "Capsule", "Foreground color",
            "Theme color role or hex color.", O::Shell, ""
        ),
        range(
            "widget.common.capsule_padding", "widget", "Capsule", "Padding", "Padding within the capsule.", O::Shell, 6,
            0, 48, 1, " px"
        ),
        range(
            "widget.common.capsule_opacity", "widget", "Capsule", "Opacity", "Background opacity.", O::Shell, 100, 0,
            100, 1, "%"
        ),
        choice(
            "widget.common.scroll_repeat", "widget", "Behavior", "Scroll repeat",
            "Choose automatic, gesture, or discrete-step processing.", O::Shell, {"Auto", "Gesture", "Steps"}
        ),
#include "widget_settings.inc"
    };
    return all;
  }
  const std::vector<Setting>& desktopWidgetSettings() {
    static const std::vector<Setting> all{
#include "desktop_widget_settings.inc"
  };
    return all;
  }
  const Page& page(std::string_view id) {
    auto it = std::ranges::find(pages(), id, &Page::id);
    if (it == pages().end()) {
      throw std::out_of_range("Unknown page");
    }
    return *it;
  }
  const Domain& domain(std::string_view id) {
    auto it = std::ranges::find(domains(), id, &Domain::id);
    if (it == domains().end()) {
      throw std::out_of_range("Unknown domain");
    }
    return *it;
  }
  const Setting& setting(std::string_view id) {
    auto it = std::ranges::find(settings(), id, &Setting::id);
    if (it == settings().end()) {
      throw std::out_of_range("Unknown setting");
    }
    return *it;
  }

  std::vector<SearchHit> search(std::string_view query) {
    std::istringstream input(lower(query));
    std::vector<std::string> terms;
    for (std::string term; input >> term;) {
      terms.push_back(term);
    }
    if (terms.empty()) {
      return {};
    }
    struct Scored {
      int score;
      SearchHit hit;
    };
    std::vector<Scored> hits;
    auto score = [&](std::string_view title, std::string_view description) {
      const auto name = lower(title);
      const auto context = lower(description);
      int total = 0;
      for (const auto& term : terms) {
        if (name.contains(term)) {
          total += 5;
        } else if (context.contains(term)) {
          total += 1;
        } else {
          return 0;
        }
      }
      return total;
    };
    for (const auto& p : pages()) {
      const auto n = score(p.title, p.summary + " " + domain(p.domain).title);
      if (n > 0) {
        hits.push_back({n + 1, {p.id, {}, {}}});
      }
    }
    for (const auto& s : settings()) {
      const auto& p = page(s.page);
      const auto n = score(s.title, s.description + " " + s.keywords + " " + s.group + " " + p.title + " " + s.id);
      if (n > 0) {
        hits.push_back({n, {s.page, s.id, {}}});
      }
    }
    std::set<std::string> seenActions;
    for (const auto& b : defaultBindings()) {
      const auto label = bindingLabel(b);
      const auto n = score(label, b.action + " " + b.trigger + " " + bindingGroup(b) + " keyboard shortcut");
      if (n > 0 && seenActions.insert(b.action).second) {
        hits.push_back({n, {"shortcuts", "", b.action}});
      }
    }
    std::ranges::stable_sort(hits, std::greater{}, &Scored::score);
    std::vector<SearchHit> result;
    for (auto& h : hits) {
      result.push_back(std::move(h.hit));
    }
    return result;
  }

  const std::vector<Rule>& defaultRules() {
    static const std::vector<Rule> rules{
        {"", "Picture-in-Picture", "", true, true, false, 100},
        {"org.gnome.Calculator", "", "", true, false, false, 100},
        {"dev.noctalia.Luciole", "", "Files", false, false, false, 100},
    };
    return rules;
  }

  Model::Model() {
    m_bars.push_back(defaultSurface(false, "default"));
    m_widgetTypes = {{"cpu", "sysmon"},           {"date", "clock"},        {"input_volume", "volume"},
                     {"output_volume", "volume"}, {"network_rx", "sysmon"}, {"network_tx", "sysmon"},
                     {"ram", "sysmon"},           {"temp", "sysmon"}};
    m_widgetValues["date"]["widget.clock.format"] = std::string("{:%a %d %b}");
    m_widgetValues["input_volume"]["widget.volume.device"] = std::string("Input");
    m_widgetValues["output_volume"]["widget.volume.device"] = std::string("Output");
    m_dock = defaultSurface(true, "dock");
    for (const auto& s : settings()) {
      if (s.page == "panels" || s.page == "dock") {
        continue;
      }
      if (s.page == "workspaces" && s.id.starts_with("output.")) {
        for (auto& out : m_workspaceOutputs) {
          out.emplace(s.id, s.initial);
        }
        continue;
      }
      if (s.page == "displays") {
        for (auto& out : m_draft.outputs) {
          out.emplace(s.id, s.initial);
        }
      } else {
        m_values.emplace(s.id, s.initial);
      }
    }
    m_draft.outputs[1]["output.mode"] = std::string("1920 × 1080");
    m_draft.outputs[1]["output.refresh"] = std::string("60 Hz");
    m_draft.outputs[1]["output.scale"] = std::string("125%");
    m_confirmed = m_draft;
  }

  const Value& Model::get(const Setting& s) const {
    if (s.page == "workspaces" && s.id.starts_with("output.")) {
      return m_workspaceOutputs[m_workspaceOutput].at(s.id);
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return s.initial;
      }
      const auto& values = desktopWidgets[m_selectedDesktopWidget].settings;
      auto it = values.find(s.id);
      return it == values.end() ? s.initial : it->second;
    }
    if (s.page == "widget") {
      auto it = m_widgetValues.find(m_selectedWidget);
      if (it != m_widgetValues.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return s.initial;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      const auto& profile = surfaceProfile(dock);
      auto it = profile.overrides.find(monitorScope(dock));
      if (it != profile.overrides.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return profile.base.at(s.id);
    }
    return s.page == "displays" ? m_draft.outputs[m_display].at(s.id) : m_values.at(s.id);
  }
  const Value& Model::get(std::string_view id) const { return get(setting(id)); }

  bool Model::set(const Setting& s, Value value) {
    if (value.index() != s.initial.index()) {
      return false;
    }
    if ((s.control == Control::Choice || s.control == Control::Application)
        && !std::ranges::contains(s.choices, std::get<std::string>(value))) {
      return false;
    }
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const int n = std::get<int>(value);
      if (n < s.minimum || n > s.maximum) {
        return false;
      }
    }
    if (s.page == "workspaces" && s.id.starts_with("output.")) {
      m_workspaceOutputs[m_workspaceOutput][s.id] = std::move(value);
      return true;
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return false;
      }
      desktopWidgets[m_selectedDesktopWidget].settings[s.id] = std::move(value);
      return true;
    }
    if (s.page == "widget") {
      if (m_selectedWidget.empty()) {
        return false;
      }
      m_widgetValues[m_selectedWidget][s.id] = std::move(value);
      return true;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base[s.id] = std::move(value);
      } else {
        profile.overrides.at(scope)[s.id] = std::move(value);
      }
      return true;
    }
    if (s.page == "displays") {
      if (displayPreviewing()) {
        return false;
      }
      if (s.id == "output.enabled"
          && !std::get<bool>(value)
          && !std::get<bool>(m_draft.outputs[1 - m_display].at(s.id))) {
        return false;
      }
      m_draft.outputs[m_display][s.id] = std::move(value);
    } else {
      m_values[s.id] = std::move(value);
      if (s.id == "accessibility.reduce_motion") {
        const bool enabled = !std::get<bool>(m_values.at(s.id));
        m_values["shell.animation.enabled"] = enabled;
        m_values["animation.enabled"] = enabled;
      }
      if (s.id == "shell.animation.enabled" || s.id == "animation.enabled") {
        m_values["accessibility.reduce_motion"] = !std::get<bool>(m_values.at("shell.animation.enabled"))
            && !std::get<bool>(m_values.at("animation.enabled"));
      }
    }
    return true;
  }

  bool Model::changed(const Setting& s) const {
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      return monitorScope(dock).empty() ? get(s) != s.initial : !inherited(s);
    }
    return s.page == "displays" ? get(s) != m_confirmed.outputs[m_display].at(s.id) : get(s) != s.initial;
  }
  bool Model::resetPage(std::string_view id) {
    if (id == "displays") {
      discardDisplayDraft();
      return true;
    }
    if (id == "panels" || id == "dock") {
      const bool dock = id == "dock";
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base = defaultSurface(dock, profile.name).base;
      } else {
        profile.overrides.at(scope).clear();
      }
      return true;
    }
    if (id == "rules") {
      rules = defaultRules();
    }
    if (id == "desktop-widgets") {
      desktopWidgets.clear();
    }
    if (id == "shortcuts") {
      bindings.reset();
    }
    for (const auto& s : settings()) {
      if (s.page == id) {
        set(s, s.initial);
      }
    }
    return true;
  }
  std::size_t Model::changedCount(std::string_view id) const {
    std::size_t count = 0;
    for (const auto& s : settings()) {
      if (s.page != "displays" && (id.empty() || s.page == id) && changed(s)) {
        ++count;
      }
    }
    if ((id.empty() || id == "displays") && displayDirty()) {
      ++count;
    }
    if ((id.empty() || id == "rules") && rules != defaultRules()) {
      ++count;
    }
    if ((id.empty() || id == "shortcuts") && bindings.changed()) {
      ++count;
    }
    if ((id.empty() || id == "desktop-widgets") && !desktopWidgets.empty()) {
      ++count;
    }
    return count;
  }
  void Model::addDesktopWidget(std::string type) {
    std::string id = type;
    for (int n = 2; std::ranges::any_of(desktopWidgets, [&](const auto& w) { return w.id == id; }); ++n) {
      id = type + "_" + std::to_string(n);
    }
    DesktopWidget widget;
    widget.id = std::move(id);
    widget.type = std::move(type);
    widget.x = 320 + static_cast<int>(desktopWidgets.size() % 4) * 200;
    widget.y = 200 + static_cast<int>(desktopWidgets.size() / 4) * 180;
    desktopWidgets.push_back(std::move(widget));
  }
  bool Model::moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion) {
    auto valid = [](std::string_view id) { return id == "bar.start" || id == "bar.center" || id == "bar.end"; };
    if (!valid(source) || !valid(target)) {
      return false;
    }
    auto from = std::get<StringList>(get(source));
    if (index >= from.size()) {
      return false;
    }
    auto into = source == target ? from : std::get<StringList>(get(target));
    if (insertion > into.size()) {
      return false;
    }
    if (source == target) {
      if (insertion == index || insertion == index + 1) {
        return false;
      }
      auto item = std::move(from[index]);
      from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
      if (insertion > index) {
        --insertion;
      }
      from.insert(from.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
      return set(setting(source), std::move(from));
    }
    if (std::ranges::contains(into, from[index])) {
      return false;
    }
    auto item = std::move(from[index]);
    from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
    into.insert(into.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
    set(setting(source), std::move(from));
    set(setting(target), std::move(into));
    return true;
  }

  std::string Model::widgetType(std::string_view name) const {
    auto it = m_widgetTypes.find(name);
    return it != m_widgetTypes.end() ? it->second : std::string(name);
  }
  std::string Model::addWidget(std::string type) {
    std::string name = type;
    auto used = [&](std::string_view candidate) {
      if (m_widgetTypes.contains(candidate)) {
        return true;
      }
      for (const auto& bar : m_bars) {
        for (const auto& key : {"bar.start", "bar.center", "bar.end"}) {
          if (std::ranges::contains(std::get<StringList>(bar.base.at(key)), candidate)) {
            return true;
          }
          for (const auto& [_, scope] : bar.overrides) {
            if (scope.contains(key) && std::ranges::contains(std::get<StringList>(scope.at(key)), candidate)) {
              return true;
            }
          }
        }
      }
      return false;
    };
    for (int i = 2; used(name); ++i) {
      name = type + "_" + std::to_string(i);
    }
    m_widgetTypes[name] = std::move(type);
    return name;
  }
  void Model::resetWidget() { m_widgetValues.erase(m_selectedWidget); }

  SurfaceProfile Model::defaultSurface(bool dock, std::string name) {
    SurfaceProfile p{.name = std::move(name), .base = {}, .overrides = {}};
    for (const auto& s : settings()) {
      if (s.page == (dock ? "dock" : "panels")) {
        p.base.emplace(s.id, s.initial);
      }
    }
    return p;
  }
  SurfaceProfile& Model::mutableSurfaceProfile(bool dock) { return dock ? m_dock : m_bars.at(m_bar); }
  const SurfaceProfile& Model::surfaceProfile(bool dock) const { return dock ? m_dock : m_bars.at(m_bar); }
  std::string Model::monitorScope(bool dock) const { return dock ? m_dockScope : m_barScope; }
  void Model::selectMonitorScope(bool dock, std::string scope) {
    if (scope.empty() || surfaceProfile(dock).overrides.contains(scope)) {
      (dock ? m_dockScope : m_barScope) = std::move(scope);
    }
  }
  bool Model::addMonitorOverride(bool dock, std::string monitor) {
    if (monitor.empty()) {
      return false;
    }
    auto& overrides = mutableSurfaceProfile(dock).overrides;
    if (!overrides.try_emplace(monitor).second) {
      return false;
    }
    selectMonitorScope(dock, std::move(monitor));
    return true;
  }
  void Model::removeMonitorOverride(bool dock) {
    mutableSurfaceProfile(dock).overrides.erase(monitorScope(dock));
    selectMonitorScope(dock, {});
  }
  bool Model::inherited(const Setting& s) const {
    bool dock = s.page == "dock";
    if (s.page != "panels" && !dock) {
      return false;
    }
    const auto scope = monitorScope(dock);
    return !scope.empty() && !surfaceProfile(dock).overrides.at(scope).contains(s.id);
  }
  void Model::resetInherited(const Setting& s) {
    const bool dock = s.page == "dock";
    const auto scope = monitorScope(dock);
    if (!scope.empty()) {
      mutableSurfaceProfile(dock).overrides.at(scope).erase(s.id);
    }
  }
  void Model::selectBar(std::size_t index) {
    if (index < m_bars.size()) {
      m_bar = index;
      m_barScope.clear();
    }
  }
  namespace {
    bool validBarName(std::string_view n) {
      return !n.empty()
          && std::ranges::all_of(n, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
    }
  } // namespace
  bool Model::addBar(std::string name) {
    if (!validBarName(name) || std::ranges::any_of(m_bars, [&](const auto& b) { return b.name == name; })) {
      return false;
    }
    m_bars.push_back(defaultSurface(false, std::move(name)));
    selectBar(m_bars.size() - 1);
    return true;
  }
  bool Model::renameBar(std::string name) {
    if (!validBarName(name)
        || std::ranges::any_of(m_bars, [&](const auto& b) { return &b != &m_bars[m_bar] && b.name == name; })) {
      return false;
    }
    m_bars[m_bar].name = std::move(name);
    return true;
  }
  bool Model::deleteBar() {
    if (m_bars.size() == 1) {
      return false;
    }
    m_bars.erase(m_bars.begin() + static_cast<std::ptrdiff_t>(m_bar));
    selectBar(std::min(m_bar, m_bars.size() - 1));
    return true;
  }
  bool Model::moveBar(int offset) {
    auto target = static_cast<std::ptrdiff_t>(m_bar) + offset;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(m_bars.size())) {
      return false;
    }
    std::swap(m_bars[m_bar], m_bars[static_cast<std::size_t>(target)]);
    m_bar = static_cast<std::size_t>(target);
    return true;
  }

  void Model::selectDisplay(std::size_t index) {
    if (index < 2) {
      m_display = index;
    }
  }
  bool Model::displayDirty() const { return m_draft != m_confirmed; }
  bool Model::beginDisplayPreview() {
    if (!displayDirty() || displayPreviewing()) {
      return false;
    }
    m_displayBefore = m_confirmed;
    m_confirmed = m_draft;
    return true;
  }
  void Model::keepDisplays() { m_displayBefore.reset(); }
  void Model::revertDisplays() {
    if (m_displayBefore) {
      m_confirmed = *m_displayBefore;
      m_displayBefore.reset();
    }
    m_draft = m_confirmed;
    m_reversed = m_draft.reversed;
  }
  void Model::discardDisplayDraft() { revertDisplays(); }
  bool Model::swapDisplays() {
    if (displayPreviewing()) {
      return false;
    }
    m_draft.reversed = !m_draft.reversed;
    m_reversed = m_draft.reversed;
    return true;
  }
} // namespace pollen
