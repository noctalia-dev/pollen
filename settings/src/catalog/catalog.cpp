#include "catalog/palettes.h"
#include "catalog/setting_fields.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

namespace pollen {
  using namespace fields;

  Setting::Setting(std::string key, std::string pageId, std::string groupId, Owner source, Control kind, Value value)
      : id(std::move(key)), page(std::move(pageId)), group(std::move(groupId)), owner(source), control(kind),
        initial(std::move(value)) {
    const auto segment = i18n::keySegment(StringUtils::replaceAll(id, "[]", ""));
    m_translationKey = segment.starts_with("widget.") ? "settings.widgets.settings." + segment.substr(7)
                                                      : "settings.schema." + segment;
  }

  std::string Setting::title() const { return i18n::tr(m_translationKey + ".label"); }

  std::string Setting::description() const {
    // Some fields, such as a match condition, have no help text.
    return std::string(i18n::Service::instance().lookup(m_translationKey + ".description"));
  }

  std::string optionLabel(std::string_view value) {
    // Literal values such as display IDs, font names and resolutions have no catalog entry.
    auto key = StringUtils::replaceAll(StringUtils::toLower(value), " & ", " ");
    std::ranges::replace(key, ' ', '-');
    const auto label = i18n::Service::instance().lookup("settings.options." + key);
    return std::string(label.empty() ? value : label);
  }

  StringList optionLabels(const StringList& values) {
    StringList labels;
    labels.reserve(values.size());
    for (const auto& value : values) {
      labels.push_back(optionLabel(value));
    }
    return labels;
  }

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

  namespace {
    Setting fontFamily(std::string id, std::string page, std::string group, Owner owner, std::string initial) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontFamily, std::move(initial)};
    }

    Setting fontWeight(std::string id, std::string page, std::string group, Owner owner, Value initial) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontWeight, std::move(initial)};
    }
  } // namespace

  const std::vector<Setting>& settings() {
    static const auto all = [] {
      StringList palettes{"Pollen"};
      for (const auto& scheme : schemes) {
        palettes.emplace_back(scheme.name);
      }
      std::vector<Setting> result{
          segmented("theme.mode", "appearance", "color-style", O::Shell, {"Dark", "Light", "Automatic"}),
          segmented(
              "theme.source", "appearance", "color-style", O::Shell,
              {"Built-in", "From wallpaper", "Community", "Custom"}, 0, "theme accent colors scheme"
          ),
          choice("theme.builtin", "appearance", "color-style", O::Shell, std::move(palettes)),
          range("shell.corner_radius_scale", "appearance", "color-style", O::Shell, 100, 0, 200, 10, "%"),
          fontFamily("shell.font_family", "appearance", "typography", O::Shell, "Inter"),
          range("accessibility.font_scale", "appearance", "typography", O::Shell, 100, 75, 175, 5, "%"),
          choice(
              "appearance.title_bar.mode", "decorations", "title-bar", O::Compositor,
              {"On", "Negotiated", "Forced", "Off"}, 1
          ),
          choice("appearance.title_bar.button_position", "decorations", "title-bar", O::Compositor, {"Right", "Left"}),
          toggle("theme.templates.enable_builtin_templates", "appearance", "app-integration", O::Shell, true),
          toggle("theme.pure_black_dark", "appearance", "color-style", O::Shell, false),

          toggle("wallpaper.enabled", "wallpaper", "background", O::Shell, true),
          choice(
              "wallpaper.default.path", "wallpaper", "background", O::Shell,
              {"Amber dunes", "Verdant hills", "Blue hour", "Solid color"}
          ),
          segmented(
              "wallpaper.fill_mode", "wallpaper", "background", O::Shell,
              {"Crop", "Fit", "Center", "Stretch", "Repeat", "Span"}
          ),
          toggle("wallpaper.automation.enabled", "wallpaper", "slideshow", O::Shell, false),
          stepper("wallpaper.automation.interval_seconds", "wallpaper", "slideshow", O::Shell, 1800, 1, 86400, 1, "s"),
          segmented("wallpaper.automation.order", "wallpaper", "slideshow", O::Shell, {"Random", "Alphabetical"}),
          range("wallpaper.transition_duration", "wallpaper", "transitions", O::Shell, 1500, 0, 3000, 100, " ms"),

#include "generated/surface_settings.inc"

          toggle(
              "desktop_widgets.enabled", "desktop-widgets", "desktop-widgets", O::Shell, true,
              "edit widgets widget editor"
          ),
          segmented("shell.launcher.layout", "desktop", "launcher", O::Shell, {"Full", "Simple"}),
          choice(
              "shell.launcher.default_view", "desktop", "launcher", O::Shell, {"Recent", "Pinned", "All", "Categories"}
          ),
          toggle("shell.launcher.categories", "desktop", "launcher", O::Shell, true),
          choice(
              "shell.window_switcher.style", "desktop", "window-switcher", O::Shell,
              {"Carousel", "Compact", "Grid", "Icons"}
          ),
          toggle("shell.window_switcher.mru", "desktop", "window-switcher", O::Shell, false),
          segmented(
              "shell.panel.transparency_mode", "floating-panels", "appearance", O::Shell, {"Solid", "Soft", "Glass"}, 0
          ),

          toggle("notification.enable_daemon", "notifications", "alerts", O::Shell, true),
          choice(
              "notification.position", "notifications", "alerts", O::Shell,
              {"Top right", "Top left", "Bottom right", "Bottom left"}
          ),
          toggle("notification.group_by_app", "notifications", "history", O::Shell, true),
          toggle("notification.keep_dismissed_in_history", "notifications", "history", O::Shell, true),
          toggle("osd.kinds.volume", "notifications", "on-screen-feedback", O::Shell, true),
          toggle("osd.kinds.brightness", "notifications", "on-screen-feedback", O::Shell, true),
          stepper("osd.hide_delay_ms", "notifications", "on-screen-feedback", O::Shell, 1400, 250, 10000, 50, "ms"),

          toggle("lockscreen.blurred_desktop", "login", "lock-screen", O::Shell, false),
          toggle("greeter.sync_appearance", "login", "sign-in-screen", O::Greeter, true),
          toggle("appearance.hide_logo", "login", "sign-in-screen", O::Greeter, false),
          choice("appearance.password_style", "login", "sign-in-screen", O::Greeter, {"Default", "Random"}, 0),
          toggle("lockscreen_widgets.enabled", "login", "widgets", O::Shell, false, "edit widgets widget editor"),

          choice(
              "layout.mode", "layout", "default-layout", O::Compositor, {"Stacking", "Scrolling", "Dwindle", "Master"},
              0, "tiling tiled floating split layout arrangement"
          ),
          range("layout.gap", "layout", "spacing", O::Compositor, 8, 0, 40, 2, " px"),
          range("appearance.corner_radius", "layout", "spacing", O::Compositor, 10, 0, 100, 2, " px"),
          choice("appearance.corner_shape", "layout", "spacing", O::Compositor, {"Smooth", "Circular"}),
          toggle("input.tiled_edge_resize", "layout", "interaction", O::Compositor, false),
          choice(
              "layout.scrolling.center_focused", "layout", "scrolling-layout", O::Compositor,
              {"On overflow", "Always", "Never"}, 2
          ),
          range(
              "layout.scrolling.default_extent_fraction", "layout", "scrolling-layout", O::Compositor, 50, 10, 400, 5,
              "%"
          ),
          choice(
              "layout.tabs.new_tab_position", "decorations", "tabbed-windows", O::Compositor, {"After active", "End"}, 1
          ),

          choice(
              "output.workspaces", "workspaces", "per-monitor-setup", O::Compositor,
              {"Dynamic", "Fixed count", "Named", "Global"}
          ),
          stepper("output.min_workspaces", "workspaces", "per-monitor-setup", O::Compositor, 1, 1, 64, 1),
          stepper("output.workspaces.count", "workspaces", "per-monitor-setup", O::Compositor, 4, 1, 64, 1),
          list("output.workspaces.names", "workspaces", "per-monitor-setup", O::Compositor, {}),
          choice("output.workspace_axis", "workspaces", "per-monitor-setup", O::Compositor, {"Vertical", "Horizontal"}),
          toggle("output.cyclic_workspaces", "workspaces", "per-monitor-setup", O::Compositor, false),
          toggle("layout.scrolling.center_on_overview_select", "overview", "navigation", O::Compositor, false),
          toggle("workspaces.back_and_forth", "workspaces", "switching", O::Compositor, false),
          toggle("workspaces.empty_above", "workspaces", "workspace-model", O::Compositor, false),
          choice(
              "output.layout.mode", "workspaces", "per-monitor-setup", O::Compositor,
              {"Inherit default", "Stacking", "Scrolling", "Dwindle", "Master"}
          ),

          toggle("shell.animation.enabled", "effects", "desktop-motion", O::Shell, true),
          toggle("animation.enabled", "effects", "desktop-motion", O::Compositor, true),
          range("shell.animation.speed", "effects", "desktop-motion", O::Shell, 100, 50, 200, 10, "%"),
          toggle("appearance.blur.client_requests", "effects", "visual-effects", O::Compositor, true),
          range("appearance.blur.radius", "effects", "visual-effects", O::Compositor, 5, 0, 12, 1, " px"),
          entry("effects.border", "effects", "visual-effects", O::Compositor, ""),
          entry("effects.cursor", "effects", "visual-effects", O::Compositor, ""),
          toggle("effects.border_unfocused", "effects", "visual-effects", O::Compositor, false),

          choice(
              "input.keyboard.layout", "keyboard", "layout", O::Compositor,
              {"English (US)", "German", "French", "English (UK)"}
          ),
          toggle("input.keyboard.numlock_toggle", "keyboard", "layout", O::Compositor, false),
          stepper("input.keyboard.repeat_delay", "keyboard", "key-repeat", O::Compositor, 600, 100, 1000, 50, " ms"),
          stepper("input.keyboard.repeat_rate", "keyboard", "key-repeat", O::Compositor, 25, 5, 60, 5, "/s"),
          entry("input.keyboard.options", "keyboard", "layout", O::Compositor, ""),

          range("input.mouse.sensitivity", "pointer", "mouse", O::Compositor, 0, -100, 100, 10, "%"),
          choice("input.mouse.accel_profile", "pointer", "mouse", O::Compositor, {"Adaptive", "Flat"}),
          toggle("input.mouse.natural_scroll", "pointer", "mouse", O::Compositor, false),
          toggle("input.mouse.left_handed", "pointer", "mouse", O::Compositor, false),
          toggle("input.touchpad.tap", "touchpad", "touchpad", O::Compositor, true),
          toggle("input.touchpad.natural_scroll", "touchpad", "touchpad", O::Compositor, true),
          toggle("input.touchpad.disable_while_typing", "touchpad", "touchpad", O::Compositor, true),
          choice("input.focus.follows_mouse", "pointer", "focus", O::Compositor, {"Off", "Sloppy", "Always"}),
          toggle("input.focus.hover_raises", "pointer", "focus", O::Compositor, true),
          stepper("input.focus.hover_raise_delay_ms", "pointer", "focus", O::Compositor, 0, 0, 1500, 50, " ms"),
          choice("input.tablet.map_to_output", "tablet", "tablet", O::Compositor, outputChoices),
          choice("input.touch.map_to_output", "tablet", "touch", O::Compositor, outputChoices),
          choice("general.xwayland_primary_output", "startup", "compatibility", O::Compositor, outputChoices),

          list("keybinds.cancel", "navigation-keys", "panel-navigation", O::Shell, {"Escape"}),
          list("keybinds.category_next", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+Tab"}),
          list(
              "keybinds.category_previous", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+Shift+ISO_Left_Tab"}
          ),
          list("keybinds.copy", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+c"}),
          list("keybinds.delete", "navigation-keys", "panel-navigation", O::Shell, {"Delete"}),
          list("keybinds.down", "navigation-keys", "panel-navigation", O::Shell, {"Down"}),
          list("keybinds.left", "navigation-keys", "panel-navigation", O::Shell, {"Left"}),
          list("keybinds.right", "navigation-keys", "panel-navigation", O::Shell, {"Right"}),
          list("keybinds.save", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+s"}),
          list("keybinds.select_all", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+a"}),
          list("keybinds.tab_next", "navigation-keys", "panel-navigation", O::Shell, {"Tab"}),
          list("keybinds.tab_previous", "navigation-keys", "panel-navigation", O::Shell, {"Shift+ISO_Left_Tab"}),
          list("keybinds.up", "navigation-keys", "panel-navigation", O::Shell, {"Up"}),
          list("keybinds.validate", "navigation-keys", "panel-navigation", O::Shell, {"Return", "KP_Enter", "space"}),

          toggle("output.enabled", "displays", "selected-display", O::Compositor, true),
          choice("output.mode", "displays", "selected-display", O::Compositor, {"Automatic"}),
          choice("output.refresh", "displays", "selected-display", O::Compositor, {"Automatic"}),
          choice(
              "output.scale", "displays", "selected-display", O::Compositor, {"100%", "125%", "150%", "175%", "200%"}
          ),
          choice(
              "output.transform", "displays", "selected-display", O::Compositor,
              {"Landscape", "Rotate 90°", "Rotate 180°", "Rotate 270°", "Mirrored", "Mirror and rotate 90°",
               "Mirror and rotate 180°", "Mirror and rotate 270°"}
          ),
          choice(
              "output.vrr", "displays", "display-features", O::Compositor,
              {"Off", "Fullscreen", "Always", "Any fullscreen"}, 0
          ),
          choice(
              "output.hdr", "displays", "display-features", O::Compositor, {"Auto", "Off", "On", "Fullscreen"}, 1,
              "hdr color monitor"
          ),
          choice("output.sdr_gamut", "displays", "display-features", O::Compositor, {"Native", "sRGB"}, 0),

          toggle("nightlight.enabled", "nightlight", "night-light", O::Shell, false),
          range("nightlight.temperature_night", "nightlight", "night-light", O::Shell, 4000, 2500, 6500, 100, " K"),
          range("nightlight.temperature_day", "nightlight", "night-light", O::Shell, 6500, 4000, 7500, 100, " K"),
          toggle("nightlight.force", "nightlight", "night-light", O::Shell, false),
          range("brightness.level", "nightlight", "brightness", O::Service, 80, 10, 100, 5, "%"),
          toggle("brightness.enable_ddcutil", "nightlight", "brightness", O::Shell, false),

          choice("sound.output", "sound", "playback", O::Service, {"Built-in speakers", "USB audio", "Headphones"}),
          range("sound.volume", "sound", "playback", O::Service, 60, 0, 100, 1, "%"),
          choice("sound.input", "sound", "recording", O::Service, {"Built-in microphone", "USB microphone"}),
          range("sound.input_volume", "sound", "recording", O::Service, 70, 0, 100, 1, "%"),
          toggle("audio.enable_sounds", "sound", "desktop-sounds", O::Shell, true),
          range("audio.sound_volume", "sound", "desktop-sounds", O::Shell, 50, 0, 100, 5, "%"),
          toggle("audio.enable_overdrive", "sound", "playback", O::Shell, false),

          toggle("network.wifi", "network", "wi-fi", O::Service, true),
          choice("network.active", "network", "wi-fi", O::Service, {"Home", "Studio", "Guest"}),
          toggle("bluetooth.enabled", "bluetooth", "general", O::Service, true),
          toggle("bluetooth.connect_when_enabled", "bluetooth", "general", O::Shell, false),
          toggle("bluetooth.connection_notifications", "bluetooth", "general", O::Shell, false),

          choice("power.profile", "power", "power-profile", O::Service, {"Balanced", "Power saver", "Performance"}),
          toggle("idle.behavior.lock.enabled", "power", "when-idle", O::Shell, false),
          stepper("idle.behavior.lock.timeout", "power", "when-idle", O::Shell, 10, 1, 60, 1, " min"),
          toggle("idle.behavior.screen-off.enabled", "power", "when-idle", O::Shell, false),
          stepper("idle.behavior.screen-off.timeout", "power", "when-idle", O::Shell, 11, 1, 60, 1, " min"),
          toggle("lockscreen.lock_before_suspend", "power", "suspend", O::Shell, true),

          appDefault(
              "defaults.browser", "preferred-applications",
              {"firefox.desktop", "chromium.desktop", "org.gnome.Epiphany.desktop"}, "http https web link"
          ),
          appDefault(
              "defaults.email", "preferred-applications", {"thunderbird.desktop", "org.gnome.Evolution.desktop"},
              "mailto mail"
          ),
          appDefault(
              "defaults.file_manager", "preferred-applications",
              {"dev.noctalia.Luciole.desktop", "org.gnome.Nautilus.desktop", "thunar.desktop"}, "directory folders"
          ),
          appDefault(
              "defaults.terminal", "preferred-terminal",
              {"kitty.desktop", "foot.desktop", "Alacritty.desktop", "org.gnome.Console.desktop"}, "xdg-terminal-exec"
          ),
          appDefault(
              "defaults.text", "file-type-associations",
              {"org.gnome.TextEditor.desktop", "org.kde.kate.desktop", "code.desktop"}, "text editor"
          ),
          appDefault(
              "defaults.image", "file-type-associations",
              {"org.gnome.Loupe.desktop", "org.kde.gwenview.desktop", "org.gimp.GIMP.desktop"},
              "image picture photo png"
          ),
          appDefault(
              "defaults.pdf", "file-type-associations",
              {"org.gnome.Evince.desktop", "org.kde.okular.desktop", "firefox.desktop"}, "document pdf"
          ),
          appDefault("defaults.video", "file-type-associations", {"vlc.desktop", "mpv.desktop"}, "movie video"),
          choice("files.activation_mode", "apps", "files-folders", O::Files, {"Double click", "Single click"}),
          toggle("files.show_hidden", "apps", "files-folders", O::Files, false),
          toggle("files.confirm_permanent_deletion", "apps", "files-folders", O::Files, true),
          toggle("files.always_show_full_path", "apps", "files-folders", O::Files, false),

          toggle("shell.clipboard_enabled", "clipboard", "clipboard", O::Shell, true),
          stepper("shell.clipboard_history_max_entries", "clipboard", "clipboard", O::Shell, 100, 10, 10000, 10),
          toggle("shell.clipboard_keep_from_closed_apps", "clipboard", "clipboard", O::Shell, true),
          toggle("shell.telemetry_enabled", "privacy", "desktop-privacy", O::Shell, false),
          toggle("shell.offline_mode", "privacy", "desktop-privacy", O::Shell, false),
          toggle("screencast.disable_dynamic_confirmation", "privacy", "screen-sharing", O::Compositor, false),
          toggle("input.x11_input_allow", "privacy", "application-permissions", O::Compositor, false),

          range("accessibility.ui_scale", "accessibility", "readability", O::Shell, 100, 75, 175, 5, "%"),
          toggle("accessibility.high_contrast", "accessibility", "readability", O::Shell, false),
          toggle("accessibility.reduce_motion", "accessibility", "motion", O::Shell, false),
          toggle("shell.readline_shortcuts", "accessibility", "interaction", O::Shell, false),

          choice("shell.lang", "general", "language-region", O::Shell, {"", "en"}),
          entry("shell.time_format", "general", "date-time", O::Shell, "{:%H:%M}"),
          toggle("control_center.calendar.show_week_numbers", "general", "date-time", O::Shell, false),
          segmented("weather.unit", "general", "units", O::Shell, {"Celsius", "Fahrenheit"}),
#include "generated/compositor_settings.inc"
#include "generated/shell_settings.inc"
      };
      addCompositorSettings(result);
      addDesktopSettings(result);
      for (auto& s : result) {
        auto addVisible = [&](Condition c) { s.visibleWhen.push_back(std::move(c)); };
        if (s.id.starts_with("layout.stacking.drop_zone_actions.")) {
          addVisible(Condition::whenTrue("layout.stacking.drop_zones"));
        } else if (s.id.starts_with("hot_corners.") && s.id.ends_with(".action")) {
          const auto prefix = s.id.substr(0, s.id.size() - std::string_view(".action").size());
          addVisible(Condition::whenTrue(prefix + ".enabled"));
        } else if (s.page == "touchpad" && s.id.starts_with("input.touchpad.") && s.id != "input.touchpad.enabled") {
          addVisible(Condition::whenTrue("input.touchpad.enabled"));
        } else if (s.id == "idle.behavior.lock-and-suspend.timeout") {
          addVisible(Condition::whenTrue("idle.behavior.lock-and-suspend.enabled"));
        } else if (s.id == "backdrop.blur_intensity" || s.id == "backdrop.tint_intensity") {
          addVisible(Condition::whenTrue("backdrop.enabled"));
        } else if (
            s.id == "audio.sound_theme"
            || s.id == "audio.sound_volume"
            || (s.id.starts_with("audio.sound_") && s.control == Control::Toggle)
        ) {
          addVisible(Condition::whenTrue("audio.enable_sounds"));
        } else if (s.id.starts_with("system.monitor.") && s.id != "system.monitor.enabled") {
          addVisible(Condition::whenTrue("system.monitor.enabled"));
        } else if (s.id == "shell.session.grid_columns") {
          addVisible(Condition::whenTrue("shell.session.grid"));
        } else if (
            s.id == "shell.clipboard_auto_paste"
            || s.id == "shell.clipboard_history_max_entries"
            || s.id == "shell.clipboard_keep_from_closed_apps"
        ) {
          addVisible(Condition::whenTrue("shell.clipboard_enabled"));
        } else if (s.page == "displays" && s.id.starts_with("output.") && s.id != "output.enabled") {
          addVisible(Condition::whenTrue("output.enabled"));
        } else if (s.id == "bar.auto_hide_delay_ms") {
          addVisible(Condition::equal("bar.auto_hide_mode", std::string("On")));
        } else if (s.id == "bar.show_on_workspace_switch" || s.id == "bar.auto_hide_reserve_space") {
          addVisible(Condition::notEqual("bar.auto_hide_mode", std::string("Off")));
        } else if (s.id == "dock.auto_hide_reveal_delay_ms") {
          addVisible(Condition::notEqual("dock.auto_hide_mode", std::string("Off")));
        } else if (s.id.starts_with("bar.capsule_")) {
          addVisible(Condition::whenTrue("bar.capsule"));
        } else if (s.id == "dock.magnification_scale") {
          addVisible(Condition::whenTrue("dock.magnification"));
        } else if (s.id.starts_with("dock.launcher_") && s.id != "dock.launcher_position") {
          addVisible(Condition::notEqual("dock.launcher_position", std::string("None")));
        } else if (s.id == "output.workspaces.names") {
          addVisible(Condition::equal("output.workspaces", std::string("Named")));
        } else if (s.id == "output.min_workspaces") {
          addVisible(Condition::equal("output.workspaces", std::string("Dynamic")));
        } else if (s.id == "output.workspaces.count") {
          addVisible(Condition::equal("output.workspaces", std::string("Fixed count")));
        } else if (s.id == "wallpaper.automation.interval_seconds" || s.id == "wallpaper.automation.order") {
          addVisible(Condition::whenTrue("wallpaper.automation.enabled"));
        } else if (
            s.id == "dock.position"
            || s.id == "dock.icon_size"
            || s.id == "dock.auto_hide_mode"
            || s.id == "dock.magnification"
        ) {
          addVisible(Condition::whenTrue("dock.enabled"));
        } else if (s.id == "input.focus.hover_raises") {
          addVisible(Condition::notEqual("input.focus.follows_mouse", std::string("Off")));
        } else if (s.id == "input.focus.hover_raise_delay_ms") {
          addVisible(Condition::notEqual("input.focus.follows_mouse", std::string("Off")));
          addVisible(Condition::whenTrue("input.focus.hover_raises"));
        } else if (s.id == "idle.behavior.lock.timeout") {
          addVisible(Condition::whenTrue("idle.behavior.lock.enabled"));
        } else if (s.id == "idle.behavior.screen-off.timeout") {
          addVisible(Condition::whenTrue("idle.behavior.screen-off.enabled"));
        } else if (
            s.id == "nightlight.temperature_night" || s.id == "nightlight.temperature_day" || s.id == "nightlight.force"
        ) {
          addVisible(Condition::whenTrue("nightlight.enabled"));
        } else if (s.id == "network.active") {
          addVisible(Condition::whenTrue("network.wifi"));
        }
      }
      return result;
    }();
    return all;
  }

  const std::vector<Setting>& widgetSettings() {
    static const std::vector<Setting> all = [] {
      std::vector<Setting> result{
          toggle("widget.common.enabled", "widget", "behavior", O::Shell, true),
          toggle("widget.common.interactive", "widget", "behavior", O::Shell, true),
          toggle("widget.common.anchor", "widget", "behavior", O::Shell, false),
          toggle("widget.common.show_tooltip", "widget", "behavior", O::Shell, true),
          entry("widget.common.custom_label", "widget", "content", O::Shell, ""),
          toggle("widget.common.show_glyph", "widget", "content", O::Shell, true),
          range("widget.common.scale", "widget", "size-text", O::Shell, 100, 20, 250, 5, "%"),
          range("widget.common.font_scale", "widget", "size-text", O::Shell, 100, 20, 250, 1, "%"),
          fontFamily("widget.common.font_family", "widget", "size-text", O::Shell, ""),
          fontWeight("widget.common.font_weight", "widget", "size-text", O::Shell, ""),
          colorPicker("widget.common.color", "widget", "colors", O::Shell, ""),
          colorPicker("widget.common.icon_color", "widget", "colors", O::Shell, ""),
          toggle("widget.common.capsule", "widget", "capsule", O::Shell, false),
          colorPicker("widget.common.capsule_fill", "widget", "capsule", O::Shell, ""),
          colorPicker("widget.common.capsule_border", "widget", "capsule", O::Shell, ""),
          colorPicker("widget.common.capsule_foreground", "widget", "capsule", O::Shell, ""),
          range("widget.common.capsule_padding", "widget", "capsule", O::Shell, 6, 0, 48, 1, " px"),
          range("widget.common.capsule_opacity", "widget", "capsule", O::Shell, 100, 0, 100, 1, "%"),
          choice("widget.common.scroll_repeat", "widget", "behavior", O::Shell, {"Auto", "Gesture", "Steps"}),
#include "generated/widget_settings.inc"
      };
      for (auto& s : result) {
        if (s.id.starts_with("widget.common.capsule_")) {
          s.visibleWhen.push_back(Condition::whenTrue("widget.common.capsule"));
        }
      }
      return result;
    }();
    return all;
  }

  const std::vector<Setting>& desktopWidgetSettings() {
    static const std::vector<Setting> all{
#include "generated/desktop_widget_settings.inc"
  };
    return all;
  }
} // namespace pollen
