#include "palettes.h"
#include "setting_fields.h"

namespace pollen {
  using namespace fields;

  PathKind Setting::pathKind() const {
    if (control != Control::Text) {
      return PathKind::None;
    }
    if (id == "shell.avatar_path"
        || id == "lockscreen.wallpaper"
        || id == "desktop_widget.sticker.image_path"
        || id.ends_with("custom_image")) {
      return PathKind::Image;
    }
    if (id.starts_with("wallpaper.directory") || id == "shell.screenshot.directory" || id == "widget.sysmon.path") {
      return PathKind::Directory;
    }
    if (id == "theme.custom_palette") {
      return PathKind::Palette;
    }
    return PathKind::None;
  }

  const std::vector<Setting>& settings() {
    static const auto all = [] {
      StringList palettes{"Pollen"};
      for (const auto& scheme : schemes) {
        palettes.emplace_back(scheme.name);
      }
      std::vector<Setting> result{
          choice(
              "theme.mode", "appearance", "Color & style", "Color mode",
              "Change the look of the desktop and compatible apps.", O::Shell, {"Dark", "Light", "Automatic"}
          ),
          choice(
              "theme.source", "appearance", "Color & style", "Palette source",
              "Use a built-in, community or wallpaper-derived palette.", O::Shell,
              {"Built-in", "From wallpaper", "Community", "Custom"}, 0, "theme accent colors scheme"
          ),
          choice(
              "theme.builtin", "appearance", "Color & style", "Built-in palette", "Choose the built-in color scheme.",
              O::Shell, std::move(palettes)
          ),
          range(
              "shell.corner_radius_scale", "appearance", "Color & style", "Rounded corners",
              "Shape the panels, menus and controls.", O::Shell, 100, 0, 200, 10, "%"
          ),
          choice(
              "shell.font_family", "appearance", "Typography", "Interface font", "Font used by desktop surfaces.",
              O::Shell, {"Inter", "System default", "Noto Sans", "Sans Serif"}
          ),
          range(
              "accessibility.font_scale", "appearance", "Typography", "Text size",
              "Scale interface text independently of controls.", O::Shell, 100, 75, 175, 5, "%"
          ),
          choice(
              "appearance.title_bar.mode", "decorations", "Title bar", "Title bars",
              "Follow apps or choose a consistent decoration policy.", O::Compositor,
              {"On", "Negotiated", "Forced", "Off"}, 1
          ),
          choice(
              "appearance.title_bar.button_position", "decorations", "Title bar", "Window buttons",
              "Place close, maximize and minimize controls.", O::Compositor, {"Right", "Left"}
          ),
          toggle(
              "theme.templates.enable_builtin_templates", "appearance", "App integration",
              "Theme compatible applications", "Apply selected color templates to supported apps.", O::Shell, true
          ),
          toggle(
              "theme.pure_black_dark", "appearance", "Color & style", "Pure black surfaces",
              "Anchor dark colors to black on OLED displays.", O::Shell, false
          ),

          toggle(
              "wallpaper.enabled", "wallpaper", "Background", "Show wallpaper", "Display a background behind windows.",
              O::Shell, true
          ),
          choice(
              "wallpaper.default.path", "wallpaper", "Background", "Wallpaper",
              "Choose a sample wallpaper or a solid color.", O::Shell,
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
              "Time to animate between backgrounds.", O::Shell, 1500, 0, 3000, 100, " ms"
          ),

#include "surface_settings.inc"

          toggle(
              "desktop_widgets.enabled", "desktop-widgets", "Desktop widgets", "Show desktop widgets",
              "Display clocks and other widgets on the wallpaper.", O::Shell, true, "edit widgets widget editor"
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
              "Choose the treatment of floating desktop panels.", O::Shell, {"Solid", "Soft", "Glass"}, 0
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
              "How long feedback remains visible.", O::Shell, 1400, 250, 10000, 50, "ms"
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
              "Choose the password field presentation.", O::Greeter, {"Default", "Random"}, 0
          ),
          toggle(
              "lockscreen_widgets.enabled", "login", "Widgets", "Show lock screen widgets",
              "Display clocks and other widgets on the lock screen.", O::Shell, false, "edit widgets widget editor"
          ),

          choice(
              "layout.mode", "layout", "Default layout", "Window arrangement",
              "Choose how windows are organized on a workspace.", O::Compositor,
              {"Stacking", "Scrolling", "Dwindle", "Master"}, 0, "tiling tiled floating split layout arrangement"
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
              "Choose how the scrolling strip follows focus.", O::Compositor, {"On overflow", "Always", "Never"}, 2
          ),
          range(
              "layout.scrolling.default_extent_fraction", "layout", "Scrolling layout", "New column width",
              "Initial size relative to the work area.", O::Compositor, 50, 10, 400, 5, "%"
          ),
          choice(
              "layout.tabs.new_tab_position", "decorations", "Tabbed windows", "New tab placement",
              "Place a new tab after the active one or at the end.", O::Compositor, {"After active", "End"}, 1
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
              "layout.scrolling.center_on_overview_select", "overview", "Navigation", "Center selected window",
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
              {"Inherit default", "Stacking", "Scrolling", "Dwindle", "Master"}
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
              "effects.cursor", "effects", "Visual effects", "Pointer effect",
              "Choose an optional cursor shader preset.", O::Compositor, {"Off", "Trail", "Glow"}
          ),
          toggle(
              "effects.border_unfocused", "effects", "Visual effects", "Effects on unfocused windows",
              "Draw border effects beyond the active window.", O::Compositor, false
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
              "Optional advanced keymap options.", O::Compositor, ""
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
              "input.touchpad.tap", "touchpad", "Touchpad", "Tap to click",
              "Tap the surface instead of physically pressing it.", O::Compositor, true
          ),
          toggle(
              "input.touchpad.natural_scroll", "touchpad", "Touchpad", "Natural scrolling",
              "Content follows finger movement.", O::Compositor, true
          ),
          toggle(
              "input.touchpad.disable_while_typing", "touchpad", "Touchpad", "Disable while typing",
              "Avoid accidental pointer movement while typing.", O::Compositor, true
          ),
          choice(
              "input.focus.follows_mouse", "pointer", "Focus", "Focus follows pointer",
              "Choose when pointer movement changes window focus.", O::Compositor, {"Off", "Sloppy", "Always"}
          ),
          toggle(
              "input.focus.hover_raises", "pointer", "Focus", "Raise on hover",
              "Raise a window after it receives pointer focus.", O::Compositor, true
          ),
          range(
              "input.focus.hover_raise_delay_ms", "pointer", "Focus", "Raise delay",
              "Wait before raising the hovered window.", O::Compositor, 0, 0, 1500, 50, " ms"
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
              {"Landscape", "Rotate 90°", "Rotate 180°", "Rotate 270°", "Mirrored", "Mirror and rotate 90°",
               "Mirror and rotate 180°", "Mirror and rotate 270°"}
          ),
          choice(
              "output.vrr", "displays", "Display features", "Variable refresh rate",
              "Let compatible monitors adapt their refresh rate.", O::Compositor,
              {"Off", "Fullscreen", "Always", "Any fullscreen"}, 0
          ),
          choice(
              "output.hdr", "displays", "Display features", "High dynamic range (HDR)",
              "Choose HDR behavior for compatible displays.", O::Compositor, {"Auto", "Off", "On", "Fullscreen"}, 1,
              "hdr color monitor"
          ),
          choice(
              "output.sdr_gamut", "displays", "Display features", "SDR color gamut",
              "Map standard content into the display gamut.", O::Compositor, {"Native", "sRGB"}, 0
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
              "Use DDC/CI for compatible external displays.", O::Shell, false
          ),

          choice(
              "sound.output", "sound", "Playback", "Output device", "Choose where you hear audio.", O::Service,
              {"Built-in speakers", "USB audio", "Headphones"}
          ),
          range(
              "sound.volume", "sound", "Playback", "Output volume", "Master playback volume.", O::Service, 60, 0, 100,
              1, "%"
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
              "Make additional gain available when needed.", O::Shell, false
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
              {"org.gnome.Loupe.desktop", "org.kde.gwenview.desktop", "org.gimp.GIMP.desktop"},
              "image picture photo png"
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
              "Use the full path in the location bar.", O::Files, false
          ),

          toggle(
              "shell.clipboard_enabled", "clipboard", "Clipboard", "Clipboard history",
              "Keep recently copied items available.", O::Shell, true
          ),
          range(
              "shell.clipboard_history_max_entries", "clipboard", "Clipboard", "History size",
              "Number of recent unpinned items to keep.", O::Shell, 100, 10, 500, 10, " items"
          ),
          toggle(
              "shell.clipboard_keep_from_closed_apps", "clipboard", "Clipboard", "Keep items from closed apps",
              "Keep the last copied item after its source app closes.", O::Shell, true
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
              "Legacy applications may control desktop input without a prompt.", O::Compositor, false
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
              "Use familiar readline shortcuts in desktop text fields.", O::Shell, false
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
      addCompositorSettings(result);
      addDesktopSettings(result);
      return result;
    }();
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
} // namespace pollen
