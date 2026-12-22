#include "catalog/setting_fields.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/dock.h"
#include "util/string_utils.h"

namespace pollen {
  using namespace fields;

  Setting::Setting(std::string key, std::string pageId, std::string groupId, Owner ownedBy, Control kind, Value value)
      : id(std::move(key)), page(std::move(pageId)), group(std::move(groupId)), owner(ownedBy), control(kind),
        initial(std::move(value)), storage(Storage::Local) {
    if (owner == Owner::Shell) {
      storage = Storage::Desktop;
    } else if (owner == Owner::Compositor) {
      storage = Storage::Compositor;
    }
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
      std::vector<Setting> result;
      addPaletteSettings(result);
      result.append_range(
          std::vector<Setting>{
              range("shell.corner_radius_scale", "appearance", "color-style", O::Shell, 100, 0, 200, 10, "%")
                  .effect(Effect::Theme)
                  .desktopPercent()
                  .asEssential(),
              fontFamily("shell.font_family", "appearance", "typography", O::Shell, "")
                  .effect(Effect::Font)
                  .emptyLabel("settings.options.sans-serif"),
              range("shell.font_size", "appearance", "typography", O::Shell, 14, 10, 24, 1, " px")
                  .effect(Effect::Font)
                  .asEssential(),
              choice(
                  "appearance.title_bar.mode", "decorations", "title-bar", O::Compositor,
                  {"On", "Negotiated", "Forced", "Off"}, 1
              )
                  .asEssential(),
              choice(
                  "appearance.title_bar.button_position", "decorations", "title-bar", O::Compositor, {"Right", "Left"}
              )
                  .asEssential(),
              toggle("theme.pure_black_dark", "appearance", "color-style", O::Shell, false).effect(Effect::Theme),

              toggle("wallpaper.enabled", "wallpaper", "background", O::Shell, true),
              segmented(
                  "wallpaper.fill_mode", "wallpaper", "background", O::Shell,
                  {"Crop", "Fit", "Center", "Stretch", "Repeat", "Span"}
              )
                  .desktopToken("Crop", "crop")
                  .desktopToken("Fit", "fit")
                  .desktopToken("Center", "center")
                  .desktopToken("Stretch", "stretch")
                  .desktopToken("Repeat", "repeat")
                  .desktopToken("Span", "span")
                  .asEssential(),
              toggle("wallpaper.automation.enabled", "wallpaper", "slideshow", O::Shell, false).asEssential(),
              stepper(
                  "wallpaper.automation.interval_seconds", "wallpaper", "slideshow", O::Shell, 1800, 1, 86400, 1, "s"
              )
                  .showWhen("wallpaper.automation.enabled")
                  .asEssential(),
              segmented("wallpaper.automation.order", "wallpaper", "slideshow", O::Shell, {"Random", "Alphabetical"})
                  .showWhen("wallpaper.automation.enabled")
                  .desktopToken("Random", "random")
                  .desktopToken("Alphabetical", "alphabetical"),
              range(
                  "wallpaper.transition_duration", "wallpaper", "transitions", O::Shell, 1500, 100, 30000, 100, " ms"
              ),

          }
      );
      result.append_range(inStorage(
          Storage::Bar,
          {
              list("bar.start", "bars", "widget-sections", O::Shell, {"launcher", "wallpaper", "workspaces"}),
              list("bar.center", "bars", "widget-sections", O::Shell, {"clock"}),
              list(
                  "bar.end", "bars", "widget-sections", O::Shell,
                  {"media", "tray", "notifications", "clipboard", "network", "bluetooth", "volume", "brightness",
                   "battery", "control-center", "session"}
              ),
              toggle("bar.enabled", "bars", "behavior", O::Shell, true).asEssential(),
              segmented("bar.position", "bars", "behavior", O::Shell, {"Top", "Bottom", "Left", "Right"}, 0)
                  .asEssential(),
              segmented("bar.auto_hide_mode", "bars", "behavior", O::Shell, {"Off", "On", "Smart"}, 0).asEssential(),
              stepper("bar.auto_hide_delay_ms", "bars", "behavior", O::Shell, 0, 0, 600000, 1000, "ms")
                  .showWhen("bar.auto_hide_mode", std::string("On")),
              toggle("bar.show_on_workspace_switch", "bars", "behavior", O::Shell, true)
                  .showUnless("bar.auto_hide_mode", std::string("Off")),
              toggle("bar.reserve_space", "bars", "behavior", O::Shell, true),
              range("bar.thickness", "bars", "layout-spacing", O::Shell, 34, 10, 120, 1, " px").asEssential(),
              toggle("bar." + std::string(desktop::ipc::kFitContent), "bars", "layout-spacing", O::Shell, false),
              range("bar.frame_thickness", "bars", "layout-spacing", O::Shell, 0, 0, 32, 1, " px"),
              range("bar.scale", "bars", "layout-spacing", O::Shell, 100, 50, 400, 5, "%"),
              length("bar.margin_ends", "bars", "layout-spacing", O::Shell, 100),
              stepper("bar.margin_edge", "bars", "layout-spacing", O::Shell, 0, 0, 4096, 1, "px"),
              range("bar.padding", "bars", "layout-spacing", O::Shell, 14, 0, 80, 1, " px"),
              range("bar.widget_spacing", "bars", "layout-spacing", O::Shell, 6, 0, 32, 1, " px"),
              range("bar.radius", "bars", "shape", O::Shell, 12, 0, 80, 1, " px").asEssential(),
              toggle("bar.concave_edge_corners", "bars", "shape", O::Shell, true),
              colorPicker("bar.border", "bars", "shape", O::Shell, "outline_variant"),
              range("bar.border_width", "bars", "shape", O::Shell, 0, 0, 200, 5, " × 0.1 px"),
              range("bar.background_opacity", "bars", "effects", O::Shell, 100, 0, 100, 1, "%").asEssential(),
              toggle("bar.compositor_blur", "bars", "effects", O::Shell, true),
              toggle("bar.shadow", "bars", "effects", O::Shell, true),
              fontFamily("bar.font_family", "bars", "widget-defaults", O::Shell, "").inherit("shell.font_family"),
              fontWeight("bar.font_weight", "bars", "widget-defaults", O::Shell, 500).weightOf("bar.font_family"),
              range("bar.font_scale", "bars", "widget-defaults", O::Shell, 100, 20, 250, 1, "%"),
              colorPicker("bar.color", "bars", "widget-defaults", O::Shell, "on_surface"),
              colorPicker("bar.icon_color", "bars", "widget-defaults", O::Shell, "on_surface"),
              toggle("bar.show_tooltip", "bars", "widget-defaults", O::Shell, true),
              toggle("bar.capsule", "bars", "widget-defaults", O::Shell, false).asEssential(),
              range("bar.capsule_thickness", "bars", "widget-defaults", O::Shell, 76, 10, 100, 1, "%")
                  .showWhen("bar.capsule"),
              colorPicker("bar.capsule_fill", "bars", "widget-defaults", O::Shell, "surface_container")
                  .showWhen("bar.capsule"),
              range("bar.capsule_padding", "bars", "widget-defaults", O::Shell, 6, 0, 48, 1, " px")
                  .showWhen("bar.capsule"),
              range("bar.capsule_opacity", "bars", "widget-defaults", O::Shell, 100, 0, 100, 1, "%")
                  .showWhen("bar.capsule"),
          }
      ));
      result.append_range(
          std::vector<Setting>{

              toggle(
                  "desktop_widgets.enabled", "desktop-widgets", "desktop-widgets", O::Shell, true,
                  "edit widgets widget editor"
              )
                  .asEssential(),
              segmented(
                  "shell.panel.transparency_mode", "panels", "appearance", O::Shell, {"Solid", "Soft", "Glass"}, 0
              )
                  .desktopToken("Solid", "solid")
                  .desktopToken("Soft", "soft")
                  .desktopToken("Glass", "glass")
                  .asEssential(),

              toggle("notification.enable_daemon", "notifications", "alerts", O::Shell, true),
              choice(
                  "notification.position", "notifications", "alerts", O::Shell,
                  {"Top right", "Top left", "Top center", "Bottom right", "Bottom left", "Bottom center"}
              )
                  .desktopChoices()
                  .asEssential(),
              toggle("notification.group_by_app", "notifications", "history", O::Shell, true),
              toggle("notification.keep_dismissed_in_history", "notifications", "history", O::Shell, true),
              toggle("osd.enabled", "notifications", "osd", O::Shell, true).asEssential(),
              toggle("osd.kinds.volume", "notifications", "osd", O::Shell, true),
              toggle("osd.kinds.brightness", "notifications", "osd", O::Shell, true),
              stepper("osd.hide_delay_ms", "notifications", "osd", O::Shell, 1400, 250, 10000, 50, "ms"),

              toggle("greeter.sync_appearance", "login", "sign-in-screen", O::Greeter, true),
              toggle("appearance.hide_logo", "login", "sign-in-screen", O::Greeter, false),
              choice("appearance.password_style", "login", "sign-in-screen", O::Greeter, {"Default", "Random"}, 0),

              choice(
                  "layout.mode", "layout", "default-layout", O::Compositor,
                  {"Stacking", "Scrolling", "Dwindle", "Master"}, 0, "tiling tiled floating split layout arrangement"
              )
                  .effect(Effect::Rebuild)
                  .unlisted()
                  .asEssential(),
              range("layout.gap", "layout", "spacing", O::Compositor, 8, 0, 40, 2, " px")
                  .readRange(0, 500)
                  .asEssential(),
              range("appearance.corner_radius", "layout", "spacing", O::Compositor, 10, 0, 100, 2, " px").asEssential(),
              toggle("input.tiled_edge_resize", "layout", "window-behavior", O::Compositor, false),
              choice(
                  "layout.scrolling.center_focused", "layout", "scrolling-layout", O::Compositor,
                  {"On overflow", "Always", "Never"}, 2
              )
                  .showWhen("layout.mode", std::string("Scrolling")),
              range(
                  "layout.scrolling.default_extent_fraction", "layout", "scrolling-layout", O::Compositor, 50, 10, 400,
                  5, "%"
              )
                  .scale(100)
                  .showWhen("layout.mode", std::string("Scrolling")),
              choice(
                  "layout.tabs.new_tab_position", "decorations", "tabbed-windows", O::Compositor,
                  {"After active", "End"}, 1
              ),

              choice(
                  "output.workspaces", "workspaces", "per-monitor-setup", O::Compositor,
                  {"Dynamic", "Fixed count", "Named", "Global"}
              )
                  .storeIn(Storage::Output),
              stepper("output.min_workspaces", "workspaces", "per-monitor-setup", O::Compositor, 1, 1, 64, 1)
                  .showWhen("output.workspaces", std::string("Dynamic"))
                  .storeIn(Storage::Output),
              stepper("output.workspaces.count", "workspaces", "per-monitor-setup", O::Compositor, 4, 1, 64, 1)
                  .showWhen("output.workspaces", std::string("Fixed count"))
                  .storeIn(Storage::Output),
              list("output.workspaces.names", "workspaces", "per-monitor-setup", O::Compositor, {})
                  .showWhen("output.workspaces", std::string("Named"))
                  .storeIn(Storage::Output),
              choice(
                  "output.workspace_axis", "workspaces", "per-monitor-setup", O::Compositor, {"Vertical", "Horizontal"}
              )
                  .storeIn(Storage::Output),
              toggle("output.cyclic_workspaces", "workspaces", "per-monitor-setup", O::Compositor, false)
                  .storeIn(Storage::Output),
              toggle("workspaces.back_and_forth", "workspaces", "workspace-behavior", O::Compositor, false),
              toggle("workspaces.empty_above", "workspaces", "workspace-behavior", O::Compositor, false),
              choice(
                  "output.layout.mode", "workspaces", "per-monitor-setup", O::Compositor,
                  {"Inherit default", "Stacking", "Scrolling", "Dwindle", "Master"}
              )
                  .storeIn(Storage::Output),

              toggle("shell.animation.enabled", "effects", "desktop-motion", O::Shell, true),
              toggle("animation.enabled", "effects", "desktop-motion", O::Compositor, true),
              range("shell.animation.speed", "effects", "desktop-motion", O::Shell, 100, 50, 200, 10, "%")
                  .desktopPercent(),

              choice(
                  "input.keyboard.layout", "keyboard", "layout", O::Compositor,
                  {"English (US)", "German", "French", "English (UK)"}
              )
                  .emptyAbsent()
                  .custom()
                  .asEssential(),
              toggle("input.keyboard.numlock_toggle", "keyboard", "layout", O::Compositor, false).asEssential(),
              stepper("input.keyboard.repeat_delay", "keyboard", "key-repeat", O::Compositor, 600, 100, 1000, 50, " ms")
                  .readRange(0, 10000),
              stepper("input.keyboard.repeat_rate", "keyboard", "key-repeat", O::Compositor, 25, 5, 60, 5, "/s")
                  .readRange(0, 1000),
              entry("input.keyboard.options", "keyboard", "layout", O::Compositor, ""),

              range("input.mouse.sensitivity", "pointer", "mouse", O::Compositor, 0, -100, 100, 10, "%").asEssential(),
              choice("input.mouse.accel_profile", "pointer", "mouse", O::Compositor, {"Adaptive", "Flat"}),
              toggle("input.mouse.natural_scroll", "pointer", "mouse", O::Compositor, false).asEssential(),
              toggle("input.mouse.left_handed", "pointer", "mouse", O::Compositor, false),
              toggle("input.touchpad.tap", "touchpad", "touchpad", O::Compositor, true)
                  .showWhen("input.touchpad.enabled")
                  .asEssential(),
              toggle("input.touchpad.natural_scroll", "touchpad", "touchpad", O::Compositor, true)
                  .showWhen("input.touchpad.enabled")
                  .asEssential(),
              toggle("input.touchpad.disable_while_typing", "touchpad", "touchpad", O::Compositor, true)
                  .showWhen("input.touchpad.enabled"),
              choice("input.focus.follows_mouse", "pointer", "focus", O::Compositor, {"Off", "Sloppy", "Always"}),
              toggle("input.focus.hover_raises", "pointer", "focus", O::Compositor, true)
                  .showUnless("input.focus.follows_mouse", std::string("Off")),
              stepper("input.focus.hover_raise_delay_ms", "pointer", "focus", O::Compositor, 0, 0, 1500, 50, " ms")
                  .readRange(0, 10000)
                  .showUnless("input.focus.follows_mouse", std::string("Off"))
                  .showWhen("input.focus.hover_raises"),
              choice("input.tablet.map_to_output", "tablet", "tablet", O::Compositor, outputChoices)
                  .labels(ChoiceSource::Outputs),
              choice("input.touch.map_to_output", "tablet", "touch", O::Compositor, outputChoices)
                  .labels(ChoiceSource::Outputs),

              toggle("output.enabled", "displays", "selected-display", O::Compositor, true).storeIn(Storage::Output),
              choice("output.mode", "displays", "selected-display", O::Compositor, {"Automatic"})
                  .showWhen("output.enabled")
                  .labels(ChoiceSource::DisplayModes)
                  .storeIn(Storage::Output),
              choice("output.refresh", "displays", "selected-display", O::Compositor, {"Automatic"})
                  .showWhen("output.enabled")
                  .labels(ChoiceSource::DisplayModes)
                  .storeIn(Storage::Output),
              choice(
                  "output.scale", "displays", "selected-display", O::Compositor,
                  {"100%", "125%", "150%", "175%", "200%"}
              )
                  .scale(100)
                  .showWhen("output.enabled")
                  .storeIn(Storage::Output),
              choice(
                  "output.transform", "displays", "selected-display", O::Compositor,
                  {"Landscape", "Rotate 90°", "Rotate 180°", "Rotate 270°", "Mirrored", "Mirror and rotate 90°",
                   "Mirror and rotate 180°", "Mirror and rotate 270°"}
              )
                  .showWhen("output.enabled")
                  .storeIn(Storage::Output),
              choice(
                  "output.vrr", "displays", "display-features", O::Compositor,
                  {"Off", "Fullscreen", "Always", "Any fullscreen"}, 0
              )
                  .token("Off", std::string("disabled"))
                  .showWhen("output.enabled")
                  .storeIn(Storage::Output),
              choice(
                  "output.hdr", "displays", "display-features", O::Compositor, {"Auto", "Off", "On", "Fullscreen"}, 1,
                  "hdr color monitor"
              )
                  .showWhen("output.enabled")
                  .storeIn(Storage::Output),

              toggle("nightlight.enabled", "nightlight", "night-light", O::Shell, false).asEssential(),
              range("nightlight.temperature_night", "nightlight", "night-light", O::Shell, 4000, 2500, 6500, 100, " K")
                  .effect(Effect::Rebuild)
                  .showWhen("nightlight.enabled")
                  .asEssential(),
              range("nightlight.temperature_day", "nightlight", "night-light", O::Shell, 6500, 4000, 7500, 100, " K")
                  .effect(Effect::Rebuild)
                  .showWhen("nightlight.enabled"),
              toggle("nightlight.force", "nightlight", "night-light", O::Shell, false).showWhen("nightlight.enabled"),
              toggle("brightness.enable_ddcutil", "nightlight", "brightness", O::Shell, true),
              toggle("audio.enable_sounds", "sound", "desktop-sounds", O::Shell, true).asEssential(),
              range("audio.sound_volume", "sound", "desktop-sounds", O::Shell, 50, 0, 100, 5, "%")
                  .desktopPercent()
                  .showWhen("audio.enable_sounds")
                  .asEssential(),
              toggle("audio.enable_overdrive", "sound", "playback", O::Shell, false),

              toggle("bluetooth.connect_when_enabled", "bluetooth", "general", O::Shell, false).asEssential(),
              toggle("bluetooth.connection_notifications", "bluetooth", "general", O::Shell, false),

              toggle("idle.behavior.lock.enabled", "power", "when-idle", O::Shell, false).asEssential(),
              stepper("idle.behavior.lock.timeout", "power", "when-idle", O::Shell, 10, 1, 60, 1, " min")
                  .desktopMinutes()
                  .showWhen("idle.behavior.lock.enabled")
                  .asEssential(),
              toggle("idle.behavior.screen-off.enabled", "power", "when-idle", O::Shell, false).asEssential(),
              stepper("idle.behavior.screen-off.timeout", "power", "when-idle", O::Shell, 11, 1, 60, 1, " min")
                  .desktopMinutes()
                  .showWhen("idle.behavior.screen-off.enabled")
                  .asEssential(),
              toggle("lockscreen.lock_before_suspend", "power", "when-idle", O::Shell, true),

              // TODO: fake data. Default app candidates come from the sample applications() list.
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
                  {"kitty.desktop", "foot.desktop", "Alacritty.desktop", "org.gnome.Console.desktop"},
                  "xdg-terminal-exec"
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
              stepper("shell.clipboard_history_max_entries", "clipboard", "clipboard", O::Shell, 100, 10, 10000, 10)
                  .showWhen("shell.clipboard_enabled"),
              toggle("shell.clipboard_keep_from_closed_apps", "clipboard", "clipboard", O::Shell, true)
                  .showWhen("shell.clipboard_enabled"),
              toggle("shell.offline_mode", "privacy", "desktop-privacy", O::Shell, false),
              toggle("screencast.disable_dynamic_confirmation", "privacy", "desktop-privacy", O::Compositor, false),
              toggle("input.x11_input_allow", "privacy", "desktop-privacy", O::Compositor, false),

              range("accessibility.ui_scale", "accessibility", "readability", O::Shell, 100, 75, 175, 5, "%")
                  .desktopPercent()
                  .asEssential(),
              toggle("accessibility.high_contrast", "accessibility", "readability", O::Shell, false)
                  .effect(Effect::Theme)
                  .asEssential(),
              toggle("accessibility.reduce_motion", "accessibility", "readability", O::Shell, false)
                  .storeIn(Storage::Motion)
                  .asEssential(),

              choice("shell.lang", "general", "language-region", O::Shell, {"", "en"})
                  .labels(ChoiceSource::Languages)
                  .effect(Effect::Language)
                  .asEssential(),
              entry("shell.time_format", "general", "date-time", O::Shell, "{:%H:%M}").asEssential(),
              toggle("control_center.calendar.show_week_numbers", "general", "calendar", O::Shell, false),
              segmented("weather.unit", "general", "weather", O::Shell, {"Celsius", "Fahrenheit"})
                  .desktopToken("Celsius", "metric")
                  .desktopToken("Fahrenheit", "imperial")
                  .asEssential(),
              toggle("animation.border.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.dialogs.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.dim_unfocused.enabled", "effects", "window-animations", O::Compositor, true),
              range("animation.dim_unfocused.dim", "effects", "window-animations", O::Compositor, 0, 0, 100, 1, "%"),
              stepper("animation.duration_ms", "effects", "desktop-motion", O::Compositor, 250, 1, 10000, 1, "ms"),
              toggle("animation.layers.enabled", "effects", "window-animations", O::Compositor, false),
              toggle("animation.overview.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.scratchpad.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.windows_drag.physics", "effects", "window-animations", O::Compositor, false),
              toggle("animation.windows_in.enabled", "effects", "window-animations", O::Compositor, true),
              choice(
                  "animation.windows_in.style", "effects", "window-animations", O::Compositor,
                  {"Popin", "Zoom", "Slide", "Fade", "None"}, 0
              ),
              toggle("animation.windows_minimize.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.windows_move.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.windows_opacity.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.windows_out.enabled", "effects", "window-animations", O::Compositor, true),
              choice(
                  "animation.windows_out.style", "effects", "window-animations", O::Compositor,
                  {"Fade", "Slide", "Popin", "Zoom"}, 2
              ),
              toggle("animation.windows_resize.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("animation.workspaces.enabled", "effects", "window-animations", O::Compositor, true),
              toggle("appearance.blur.enabled", "effects", "blur", O::Compositor, true).asEssential(),
              range("appearance.blur.radius", "effects", "blur", O::Compositor, 5, 0, 12, 1, " px").readRange(0, 100),
              range("appearance.border_width", "decorations", "window-frame", O::Compositor, 2, 0, 100, 1, " px"),
              range("appearance.drag_opacity", "decorations", "window-frame", O::Compositor, 75, 0, 100, 1, "%"),
              toggle("appearance.shadow.enabled", "effects", "shadow", O::Compositor, true).asEssential(),
              colorPicker("colors.shadow", "effects", "shadow", O::Compositor, "#0000007f"),
              range("appearance.shadow.softness", "effects", "shadow", O::Compositor, 10, 0, 200, 1, " px"),
              toggle("appearance.tab_bar.hide_when_single", "decorations", "tab-bar", O::Compositor, false),
              choice(
                  "appearance.tab_bar.position", "decorations", "tab-bar", O::Compositor,
                  {"Top", "Bottom", "Left", "Right"}, 0
              ),
              toggle("appearance.tab_bar.visible", "decorations", "tab-bar", O::Compositor, true),
              choice(
                  "appearance.title_bar.button_glyph", "decorations", "title-bar", O::Compositor,
                  {"Always", "Hover", "Never"}, 1
              ),
              choice(
                  "appearance.title_bar.title_align", "decorations", "title-bar", O::Compositor,
                  {"Left", "Center", "Right"}, 0
              ),
              toggle("general.attach_modal_dialogs", "layout", "window-behavior", O::Compositor, true),
              toggle("general.focus_on_activate", "layout", "window-behavior", O::Compositor, false),
              toggle("general.show_cheatsheet", "startup", "when-you-sign-in", O::Compositor, true),
              toggle("general.xwayland", "startup", "compatibility", O::Compositor, true),
              toggle("input.cursor.hide_when_typing", "pointer", "cursor", O::Compositor, false),
              range("input.cursor.size", "pointer", "cursor", O::Compositor, 24, 1, 512, 1, " px"),
              entry("input.cursor.theme", "pointer", "cursor", O::Compositor, ""),
              choice("input.keyboard.track_layout", "keyboard", "layout", O::Compositor, {"Global", "Window"}, 0),
              entry("input.keyboard.variant", "keyboard", "layout", O::Compositor, ""),
              toggle("input.middle_click_paste", "pointer", "mouse", O::Compositor, true),
              toggle("input.tablet.enabled", "tablet", "tablet", O::Compositor, true),
              toggle("input.tablet.left_handed", "tablet", "tablet", O::Compositor, false),
              toggle("input.touch.enabled", "tablet", "touch", O::Compositor, true),
              toggle("input.touchpad.enabled", "touchpad", "touchpad", O::Compositor, true),
              choice(
                  "input.touchpad.gestures.four_finger.down", "gestures", "four-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 3
              ),
              choice(
                  "input.touchpad.gestures.four_finger.left", "gestures", "four-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 0
              ),
              choice(
                  "input.touchpad.gestures.four_finger.right", "gestures", "four-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 0
              ),
              choice(
                  "input.touchpad.gestures.four_finger.up", "gestures", "four-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 2
              ),
              choice(
                  "input.touchpad.gestures.three_finger.down", "gestures", "three-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 1
              ),
              choice(
                  "input.touchpad.gestures.three_finger.left", "gestures", "three-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 1
              ),
              choice(
                  "input.touchpad.gestures.three_finger.right", "gestures", "three-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 1
              ),
              choice(
                  "input.touchpad.gestures.three_finger.up", "gestures", "three-finger-swipes", O::Compositor,
                  {"None", "Workspaces", "Workspace overview", "Window overview"}, 1
              ),
              toggle("layout.dwindle.new_toward_cursor", "layout", "dwindle-layout", O::Compositor, false)
                  .showWhen("layout.mode", std::string("Dwindle")),
              toggle("layout.dwindle.preserve_split", "layout", "dwindle-layout", O::Compositor, false)
                  .showWhen("layout.mode", std::string("Dwindle")),
              range(
                  "layout.master.default_width_fraction", "layout", "master-layout", O::Compositor, 55, 10, 90, 1, "%"
              )
                  .scale(100)
                  .showWhen("layout.mode", std::string("Master")),
              toggle("layout.master.new_becomes_master", "layout", "master-layout", O::Compositor, false)
                  .showWhen("layout.mode", std::string("Master")),
              toggle("layout.master.new_on_top", "layout", "master-layout", O::Compositor, true)
                  .showWhen("layout.mode", std::string("Master")),
              choice("layout.master.position", "layout", "master-layout", O::Compositor, {"Left", "Right", "Center"}, 0)
                  .showWhen("layout.mode", std::string("Master")),
              toggle("layout.stacking.drop_zones", "layout", "stacking-layout", O::Compositor, true)
                  .showWhen("layout.mode", std::string("Stacking"))
                  .asEssential(),
              toggle("layout.tabs.middle_click_closes", "decorations", "tabbed-windows", O::Compositor, false),
              toggle("layout.tabs.scroll_switches_tabs", "decorations", "tabbed-windows", O::Compositor, true),
              toggle("overview.background_blur", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.shortcuts", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.spread.all_outputs", "overview", "window-spread", O::Compositor, true),
              toggle("overview.spread.all_workspaces", "overview", "window-spread", O::Compositor, true),
              toggle("overview.workspace_wallpaper", "overview", "workspace-overview", O::Compositor, true),
              range("overview.zoom", "overview", "workspace-overview", O::Compositor, 50, 10, 75, 1, "%"),
          }
      );
      addCompositorSettings(result);
      addDesktopSettings(result);
      return result;
    }();
    return all;
  }

  const std::vector<Setting>& widgetSettings() {
    static const std::vector<Setting> all = [] {
      std::vector<Setting> result;
      forWidget(
          result, "common",
          {
              toggle("widget.common.enabled", "widget", "behavior", O::Shell, true),
              toggle("widget.common.interactive", "widget", "behavior", O::Shell, true),
              toggle("widget.common.anchor", "widget", "behavior", O::Shell, false),
              toggle("widget.common.show_tooltip", "widget", "behavior", O::Shell, true),
              entry("widget.common.custom_label", "widget", "content", O::Shell, ""),
              toggle("widget.common.show_glyph", "widget", "content", O::Shell, true),
              range("widget.common.scale", "widget", "size-text", O::Shell, 100, 20, 250, 5, "%"),
              range("widget.common.font_scale", "widget", "size-text", O::Shell, 100, 20, 250, 1, "%"),
              fontFamily("widget.common.font_family", "widget", "size-text", O::Shell, "").inherit("bar.font_family"),
              fontWeight("widget.common.font_weight", "widget", "size-text", O::Shell, "")
                  .weightOf("widget.common.font_family"),
              colorPicker("widget.common.color", "widget", "colors", O::Shell, ""),
              colorPicker("widget.common.icon_color", "widget", "colors", O::Shell, ""),
              toggle("widget.common.capsule", "widget", "capsule", O::Shell, false),
              colorPicker("widget.common.capsule_fill", "widget", "capsule", O::Shell, "")
                  .showWhen("widget.common.capsule"),
              colorPicker("widget.common.capsule_border", "widget", "capsule", O::Shell, "")
                  .showWhen("widget.common.capsule"),
              colorPicker("widget.common.capsule_foreground", "widget", "capsule", O::Shell, "")
                  .showWhen("widget.common.capsule"),
              range("widget.common.capsule_padding", "widget", "capsule", O::Shell, 6, 0, 48, 1, " px")
                  .showWhen("widget.common.capsule"),
              range("widget.common.capsule_opacity", "widget", "capsule", O::Shell, 100, 0, 100, 1, "%")
                  .showWhen("widget.common.capsule"),
              choice("widget.common.scroll_repeat", "widget", "behavior", O::Shell, {"Auto", "Gesture", "Steps"}),
          }
      );
      forWidget(
          result, "active_window",
          {
              toggle("widget.active_window.colorize_icons", "widget", "appearance", O::Shell, false),
              range("widget.active_window.min_length", "widget", "content", O::Shell, 80, 0, 800, 1, ""),
              range("widget.active_window.max_length", "widget", "content", O::Shell, 260, 40, 800, 1, ""),
              choice(
                  "widget.active_window.title_scroll", "widget", "content", O::Shell, {"None", "Always", "On Hover"}, 0
              ),
              choice(
                  "widget.active_window.display", "widget", "content", O::Shell,
                  {"Icon and Text", "Icon Only", "Text Only"}, 0
              ),
              toggle("widget.active_window.show_empty_label", "widget", "behavior", O::Shell, false),
              entry("widget.active_window.empty_label", "widget", "content", O::Shell, ""),
          }
      );
      forWidget(
          result, "audio_visualizer",
          {
              range("widget.audio_visualizer.width", "widget", "content", O::Shell, 56, 8, 2048, 1, ""),
              range("widget.audio_visualizer.bands", "widget", "content", O::Shell, 16, 2, 128, 1, ""),
              toggle("widget.audio_visualizer.mirrored", "widget", "content", O::Shell, true),
              toggle("widget.audio_visualizer.reversed", "widget", "content", O::Shell, false),
              toggle("widget.audio_visualizer.centered", "widget", "content", O::Shell, true),
              toggle("widget.audio_visualizer.show_wave", "widget", "behavior", O::Shell, false),
              toggle("widget.audio_visualizer.show_when_idle", "widget", "behavior", O::Shell, false),
              colorPicker("widget.audio_visualizer.color_1", "widget", "appearance", O::Shell, "primary"),
              colorPicker("widget.audio_visualizer.color_2", "widget", "appearance", O::Shell, "primary"),
          }
      );
      forWidget(
          result, "battery",
          {
              choice("widget.battery.display_mode", "widget", "content", O::Shell, {"None", "Glyph", "Graphic"}, 1),
              toggle("widget.battery.show_label", "widget", "behavior", O::Shell, true),
              choice("widget.battery.label_content", "widget", "content", O::Shell, {"Percent", "Time", "Rate"}, 0),
              toggle("widget.battery.hide_when_plugged", "widget", "behavior", O::Shell, false),
              toggle("widget.battery.hide_when_full", "widget", "behavior", O::Shell, false),
              entry("widget.battery.device", "widget", "content", O::Shell, "auto"),
              colorPicker("widget.battery.warning_color", "widget", "appearance", O::Shell, "error"),
          }
      );
      forWidget(
          result, "bluetooth",
          {
              toggle("widget.bluetooth.show_label", "widget", "behavior", O::Shell, false),
              toggle("widget.bluetooth.hide_when_adapter_off", "widget", "behavior", O::Shell, false),
              toggle("widget.bluetooth.hide_when_no_connected_device", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "brightness",
          {
              toggle("widget.brightness.show_glyph", "widget", "behavior", O::Shell, true),
              toggle("widget.brightness.show_label", "widget", "behavior", O::Shell, true),
              toggle("widget.brightness.show_when_unavailable", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "clock",
          {
              entry("widget.clock.format", "widget", "content", O::Shell, "{:%H:%M}"),
              entry("widget.clock.vertical_format", "widget", "content", O::Shell, ""),
              entry("widget.clock.tooltip_format", "widget", "content", O::Shell, ""),
              entry("widget.clock.timezone", "widget", "content", O::Shell, ""),
          }
      );
      forWidget(
          result, "custom_button",
          {
              entry("widget.custom_button.label", "widget", "content", O::Shell, ""),
              entry("widget.custom_button.tooltip", "widget", "content", O::Shell, ""),
          }
      );
      forWidget(
          result, "keyboard_layout",
          {
              toggle("widget.keyboard_layout.hide_when_single_layout", "widget", "behavior", O::Shell, false),
              toggle("widget.keyboard_layout.show_glyph", "widget", "behavior", O::Shell, true),
              entry("widget.keyboard_layout.glyph", "widget", "content", O::Shell, "keyboard"),
              entry("widget.keyboard_layout.custom_image", "widget", "content", O::Shell, "").withPath(PathKind::Image),
              toggle("widget.keyboard_layout.custom_image_colorize", "widget", "appearance", O::Shell, false),
              toggle("widget.keyboard_layout.show_label", "widget", "behavior", O::Shell, true),
              segmented("widget.keyboard_layout.display", "widget", "content", O::Shell, {"Short", "Full"}, 0),
          }
      );
      forWidget(
          result, "lock_keys",
          {
              toggle("widget.lock_keys.show_caps_lock", "widget", "behavior", O::Shell, true),
              toggle("widget.lock_keys.show_num_lock", "widget", "behavior", O::Shell, true),
              toggle("widget.lock_keys.show_scroll_lock", "widget", "behavior", O::Shell, false),
              toggle("widget.lock_keys.hide_when_off", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "media",
          {
              toggle("widget.media.album_art_only", "widget", "content", O::Shell, false),
              toggle("widget.media.rotate_album_art", "widget", "content", O::Shell, false),
              toggle("widget.media.circular_album_art", "widget", "content", O::Shell, false),
              toggle("widget.media.hide_album_art", "widget", "behavior", O::Shell, false),
              toggle("widget.media.hide_artist", "widget", "behavior", O::Shell, false),
              toggle("widget.media.artist_first", "widget", "content", O::Shell, false),
              range("widget.media.min_length", "widget", "content", O::Shell, 80, 0, 800, 1, ""),
              range("widget.media.max_length", "widget", "content", O::Shell, 220, 40, 800, 1, ""),
              range("widget.media.art_size", "widget", "appearance", O::Shell, 16, 8, 96, 1, ""),
              choice(
                  "widget.media.title_scroll", "widget", "content", O::Shell,
                  {"None", "Always", "On Hover", "While Playing"}, 0
              ),
              toggle("widget.media.show_progress", "widget", "behavior", O::Shell, false),
              toggle("widget.media.hide_when_no_media", "widget", "behavior", O::Shell, false),
              toggle("widget.media.hide_when_idle", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "network",
          {
              choice("widget.network.vpn_status", "widget", "content", O::Shell, {"Replace", "Both", "Hidden"}, 0),
              toggle("widget.network.show_label", "widget", "behavior", O::Shell, true),
              toggle("widget.network.show_vpn_label", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "notifications",
          {
              toggle("widget.notifications.hide_when_no_unread", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "privacy",
          {
              toggle("widget.privacy.hide_inactive", "widget", "behavior", O::Shell, false),
              range("widget.privacy.icon_spacing", "widget", "appearance", O::Shell, 4, 0, 48, 1, ""),
              colorPicker("widget.privacy.active_color", "widget", "appearance", O::Shell, "primary"),
              colorPicker("widget.privacy.inactive_color", "widget", "appearance", O::Shell, "outline_variant"),
          }
      );
      forWidget(
          result, "spacer",
          {
              range("widget.spacer.length", "widget", "content", O::Shell, 20, 0, 400, 1, ""),
              toggle("widget.spacer.expand", "widget", "content", O::Shell, false),
          }
      );
      forWidget(
          result, "sysmon",
          {
              choice(
                  "widget.sysmon.stat", "widget", "content", O::Shell,
                  {"CPU Usage", "CPU Temperature", "CPU Freq", "GPU Temperature", "GPU Usage", "GPU VRAM",
                   "GPU VRAM Used", "RAM Used", "RAM %", "Swap %", "Disk Used %", "Disk Used", "Disk Free %",
                   "Disk Free", "Network RX", "Network TX"},
                  0
              ),
              entry("widget.sysmon.path", "widget", "content", O::Shell, "/").withPath(PathKind::Directory),
              entry("widget.sysmon.interface", "widget", "content", O::Shell, ""),
              toggle("widget.sysmon.network_speed_compact", "widget", "content", O::Shell, false),
              segmented("widget.sysmon.visualization", "widget", "content", O::Shell, {"Gauge", "Graph", "None"}, 0),
              toggle("widget.sysmon.show_cpu_cores", "widget", "behavior", O::Shell, false),
              toggle("widget.sysmon.show_value", "widget", "behavior", O::Shell, true),
              toggle("widget.sysmon.label_show_units", "widget", "content", O::Shell, true),
              range("widget.sysmon.label_min_width", "widget", "content", O::Shell, 0, 0, 200, 1, ""),
              toggle("widget.sysmon.show_glyph", "widget", "behavior", O::Shell, true),
              entry("widget.sysmon.glyph", "widget", "content", O::Shell, ""),
              entry("widget.sysmon.custom_image", "widget", "content", O::Shell, "").withPath(PathKind::Image),
              toggle("widget.sysmon.custom_image_colorize", "widget", "appearance", O::Shell, false),
              entry("widget.sysmon.custom_label", "widget", "content", O::Shell, ""),
              colorPicker("widget.sysmon.highlight_color", "widget", "appearance", O::Shell, "error"),
          }
      );
      {
        using namespace desktop::ipc::dock;
        const auto id = [](const char* key) { return std::string("widget.dock.") + key; };
        const auto token = [](const auto& choices, auto value) {
          return std::string(std::ranges::find(choices, value, &desktop::ipc::EnumOption<decltype(value)>::value)->key);
        };
        const auto options = [&](const char* key, const char* group, const auto& choices, auto initial) {
          auto field = segmented(id(key), "widget", group, O::Shell, enumChoices(choices));
          field.initial = token(choices, initial);
          for (const auto& choice : choices) {
            field.choiceLabelKeys.push_back(choice.labelKey);
          }
          return field;
        };
        const auto running = id(kShowRunning);
        const auto grouped = id(kGroupByWorkspace);
        const auto appearance = id(kAppearance);
        const auto compact = token(kAppearances, Appearance::Compact);
        auto combine = toggle(id(kCombineByApp), "widget", "apps", O::Shell, true).showWhen(running);
        combine.hiddenWhen = {
            Condition::whenTrue(grouped),
            Condition::notEqual(
                id(kWorkspaceGroupContent), token(kWorkspaceGroupContents, WorkspaceGroupContent::Icons)
            )
        };
        auto title = toggle(id(kShowWindowTitle), "widget", "apps", O::Shell, false)
                         .showUnless("bar.position", std::string("Left"))
                         .showUnless("bar.position", std::string("Right"));
        title.hiddenWhen = {Condition::whenTrue(running), Condition::whenTrue(grouped)};
        forWidget(
            result, "dock",
            {
                list(id(kPinned), "widget", "apps", O::Shell, {}).labels(ChoiceSource::Applications),
                toggle(running, "widget", "apps", O::Shell, true),
                std::move(combine),
                toggle(id(kShowInstanceCount), "widget", "apps", O::Shell, true),
                std::move(title),
                toggle(id(kShowAllOutputs), "widget", "scope", O::Shell, false),
                toggle(id(kOnlyActiveWorkspace), "widget", "scope", O::Shell, false),
                list(id(kHiddenWorkspaces), "widget", "scope", O::Shell, {}).showUnless(id(kOnlyActiveWorkspace), true),
                toggle(grouped, "widget", "workspaces", O::Shell, false).showWhen(running),
                toggle(id(kHideEmptyWorkspaces), "widget", "workspaces", O::Shell, true)
                    .showWhen(running)
                    .showWhen(grouped)
                    .showUnless(id(kOnlyActiveWorkspace), true),
                options(kWorkspaceGroupContent, "workspaces", kWorkspaceGroupContents, WorkspaceGroupContent::Icons)
                    .showWhen(running)
                    .showWhen(grouped),
                options(kWorkspaceLabel, "workspaces", kWorkspaceLabels, WorkspaceLabel::Name)
                    .showWhen(running)
                    .showWhen(grouped),
                options(kAppearance, "appearance", kAppearances, Appearance::Auto),
                range(id(kMagnificationScale), "widget", "appearance", O::Shell, 145, 100, 200, 5, "%")
                    .showUnless(appearance, compact),
                toggle(id(kIconShadow), "widget", "appearance", O::Shell, true).showUnless(appearance, compact),
                toggle(id(kPreferSymbolicIcons), "widget", "appearance", O::Shell, false),
                toggle(id(kColorizeIcons), "widget", "appearance", O::Shell, false),
            }
        );
      }
      forWidget(
          result, "text",
          {
              entry("widget.text.text", "widget", "content", O::Shell, ""),
          }
      );
      forWidget(
          result, "tray",
          {
              toggle("widget.tray.hide_passive", "widget", "behavior", O::Shell, true),
              toggle("widget.tray.match_adjacent_spacing", "widget", "appearance", O::Shell, false),
              toggle("widget.tray.drawer", "widget", "content", O::Shell, false),
              entry("widget.tray.glyph", "widget", "content", O::Shell, ""),
              range("widget.tray.drawer_columns", "widget", "content", O::Shell, 3, 1, 5, 1, ""),
              toggle("widget.tray.detached_panel", "widget", "content", O::Shell, false),
              optionalStepper("widget.tray.drawer_background_opacity", "widget", "appearance", O::Shell, 0, 100, "%"),
              toggle("widget.tray.colorize_icons", "widget", "appearance", O::Shell, false),
              segmented("widget.tray.icon_type", "widget", "content", O::Shell, {"Default", "Desktop", "Symbolic"}, 0),
          }
      );
      forWidget(
          result, "volume",
          {
              segmented("widget.volume.device", "widget", "content", O::Shell, {"Output", "Input"}, 0),
              toggle("widget.volume.show_glyph", "widget", "behavior", O::Shell, true),
              entry("widget.volume.glyph", "widget", "content", O::Shell, ""),
              entry("widget.volume.mute_glyph", "widget", "content", O::Shell, ""),
              entry("widget.volume.custom_image", "widget", "content", O::Shell, "").withPath(PathKind::Image),
              toggle("widget.volume.custom_image_colorize", "widget", "appearance", O::Shell, false),
              toggle("widget.volume.show_label", "widget", "behavior", O::Shell, true),
              toggle("widget.volume.hide_label_when_muted", "widget", "behavior", O::Shell, false),
              colorPicker("widget.volume.mute_color", "widget", "appearance", O::Shell, "error"),
              toggle("widget.volume.hide_when_inactive", "widget", "behavior", O::Shell, false),
          }
      );
      forWidget(
          result, "weather",
          {
              range("widget.weather.max_length", "widget", "content", O::Shell, 160, 40, 800, 1, ""),
              toggle("widget.weather.show_condition", "widget", "behavior", O::Shell, true),
              toggle("widget.weather.show_temperature", "widget", "behavior", O::Shell, true),
          }
      );
      forWidget(
          result, "workspaces",
          {
              toggle("widget.workspaces.hide_when_empty", "widget", "behavior", O::Shell, false),
              toggle("widget.workspaces.show_labels", "widget", "behavior", O::Shell, true),
              entry("widget.workspaces.separator", "widget", "content", O::Shell, ""),
              segmented("widget.workspaces.label_source", "widget", "content", O::Shell, {"ID", "Name"}, 0),
              toggle("widget.workspaces.labels_only_when_occupied", "widget", "content", O::Shell, false),
              range("widget.workspaces.max_label_chars", "widget", "content", O::Shell, 1, 1, 20, 1, ""),
              toggle("widget.workspaces.show_icons", "widget", "behavior", O::Shell, true),
              segmented(
                  "widget.workspaces.style", "widget", "content", O::Shell, {"Regular", "Minimal", "Focus Hint"}, 0
              ),
              range("widget.workspaces.pill_scale", "widget", "appearance", O::Shell, 100, 10, 100, 5, "%"),
              range("widget.workspaces.active_pill_size", "widget", "appearance", O::Shell, 220, 25, 800, 5, " × 0.01"),
              range(
                  "widget.workspaces.inactive_pill_size", "widget", "appearance", O::Shell, 100, 25, 800, 5, " × 0.01"
              ),
              toggle("widget.workspaces.focused_output_only", "widget", "content", O::Shell, false),
              toggle("widget.workspaces.change_color_on_hover", "widget", "appearance", O::Shell, true),
              colorPicker("widget.workspaces.focused_color", "widget", "appearance", O::Shell, "primary"),
              toggle("widget.workspaces.colorize_icons", "widget", "appearance", O::Shell, false),
              colorPicker("widget.workspaces.occupied_color", "widget", "appearance", O::Shell, "secondary"),
              colorPicker("widget.workspaces.empty_color", "widget", "appearance", O::Shell, "secondary"),
              colorPicker("widget.workspaces.urgent_color", "widget", "appearance", O::Shell, "error"),
              colorPicker("widget.workspaces.separator_color", "widget", "appearance", O::Shell, "on_surface"),
          }
      );
      return result;
    }();
    return all;
  }

  const std::vector<Setting>& desktopWidgetSettings() {
    static const auto all = inStorage(
        Storage::DesktopWidget,
        {
            toggle("desktop_widget.calendar.show_events", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.calendar.show_week_numbers", "desktop-widget", "content", O::Shell, false),
            toggle("desktop_widget.calendar.show_events_location", "desktop-widget", "content", O::Shell, false),
            segmented(
                "desktop_widget.clock.clock_style", "desktop-widget", "content", O::Shell, {"Digital", "Analog"}, 0
            ),
            entry("desktop_widget.clock.format", "desktop-widget", "content", O::Shell, "{:%H:%M}"),
            toggle("desktop_widget.clock.center_text", "desktop-widget", "content", O::Shell, true),
            entry("desktop_widget.clock.timezone", "desktop-widget", "content", O::Shell, ""),
            colorPicker("desktop_widget.clock.color", "desktop-widget", "appearance", O::Shell, "on_surface"),
            toggle("desktop_widget.clock.shadow", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.clock.circle", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.clock.show_seconds", "desktop-widget", "content", O::Shell, true),
            range("desktop_widget.audio_visualizer.bands", "desktop-widget", "content", O::Shell, 32, 4, 128, 4, ""),
            toggle("desktop_widget.audio_visualizer.mirrored", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.audio_visualizer.reversed", "desktop-widget", "content", O::Shell, false),
            toggle("desktop_widget.audio_visualizer.centered", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.audio_visualizer.show_wave", "desktop-widget", "content", O::Shell, false),
            toggle("desktop_widget.audio_visualizer.show_when_idle", "desktop-widget", "content", O::Shell, true),
            colorPicker("desktop_widget.audio_visualizer.color_1", "desktop-widget", "appearance", O::Shell, "primary"),
            colorPicker("desktop_widget.audio_visualizer.color_2", "desktop-widget", "appearance", O::Shell, "primary"),
            choice(
                "desktop_widget.fancy_audio_visualizer.visualization_mode", "desktop-widget", "content", O::Shell,
                {"Bars", "Wave", "Rings", "Bars rings", "Wave rings", "All"}, 3
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.sensitivity", "desktop-widget", "content", O::Shell, 150, 50,
                300, 10, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.rotation_speed", "desktop-widget", "content", O::Shell, 50, 0,
                200, 10, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.bar_width", "desktop-widget", "content", O::Shell, 60, 20, 100,
                10, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.wave_thickness", "desktop-widget", "content", O::Shell, 100, 30,
                200, 10, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.ring_opacity", "desktop-widget", "appearance", O::Shell, 80, 0,
                100, 10, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.inner_diameter", "desktop-widget", "content", O::Shell, 70, 0,
                100, 5, "%"
            ),
            range(
                "desktop_widget.fancy_audio_visualizer.bloom_intensity", "desktop-widget", "content", O::Shell, 50, 0,
                100, 5, "%"
            ),
            toggle("desktop_widget.fancy_audio_visualizer.fade_when_idle", "desktop-widget", "content", O::Shell, true),
            colorPicker(
                "desktop_widget.fancy_audio_visualizer.primary_color", "desktop-widget", "appearance", O::Shell,
                "primary"
            ),
            colorPicker(
                "desktop_widget.fancy_audio_visualizer.secondary_color", "desktop-widget", "appearance", O::Shell,
                "secondary"
            ),
            entry("desktop_widget.sticker.image_path", "desktop-widget", "content", O::Shell, "")
                .withPath(PathKind::Image),
            range("desktop_widget.sticker.opacity", "desktop-widget", "appearance", O::Shell, 100, 0, 100, 1, "%"),
            colorPicker("desktop_widget.weather.color", "desktop-widget", "appearance", O::Shell, "on_surface"),
            toggle("desktop_widget.weather.shadow", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.weather.show_forecast", "desktop-widget", "content", O::Shell, false),
            stepper("desktop_widget.weather.forecast_days", "desktop-widget", "content", O::Shell, 3, 1, 6, 1, ""),
            segmented(
                "desktop_widget.media_player.layout", "desktop-widget", "content", O::Shell, {"Horizontal", "Vertical"},
                0
            ),
            colorPicker("desktop_widget.media_player.color", "desktop-widget", "appearance", O::Shell, "on_surface"),
            toggle("desktop_widget.media_player.shadow", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.media_player.album_art_background", "desktop-widget", "content", O::Shell, false),
            range(
                "desktop_widget.media_player.album_art_blur", "desktop-widget", "content", O::Shell, 24, 0, 96, 4, ""
            ),
            toggle("desktop_widget.media_player.audio_visualizer", "desktop-widget", "content", O::Shell, false),
            toggle("desktop_widget.media_player.hide_when_no_media", "desktop-widget", "content", O::Shell, false),
            entry("desktop_widget.label.title", "desktop-widget", "content", O::Shell, "Title"),
            entry("desktop_widget.label.description", "desktop-widget", "content", O::Shell, ""),
            colorPicker("desktop_widget.label.color", "desktop-widget", "appearance", O::Shell, "on_surface"),
            range("desktop_widget.label.opacity", "desktop-widget", "appearance", O::Shell, 100, 0, 100, 1, "%"),
            toggle("desktop_widget.label.shadow", "desktop-widget", "content", O::Shell, true),
            toggle("desktop_widget.button.background", "desktop-widget", "content", O::Shell, true),
            entry("desktop_widget.button.glyph", "desktop-widget", "content", O::Shell, "heart"),
            entry("desktop_widget.button.label", "desktop-widget", "content", O::Shell, ""),
            entry("desktop_widget.button.command", "desktop-widget", "content", O::Shell, ""),
            choice(
                "desktop_widget.button.variant", "desktop-widget", "content", O::Shell,
                {"Default", "Primary", "Secondary", "Outline", "Ghost", "Destructive"}, 0
            ),
            colorPicker("desktop_widget.button.color", "desktop-widget", "appearance", O::Shell, ""),
            colorPicker("desktop_widget.button.hover_background", "desktop-widget", "content", O::Shell, ""),
            entry("desktop_widget.sysmon.interface", "desktop-widget", "content", O::Shell, ""),
            toggle("desktop_widget.sysmon.network_speed_compact", "desktop-widget", "content", O::Shell, false),
            segmented(
                "desktop_widget.sysmon.gauge_layout", "desktop-widget", "content", O::Shell, {"Horizontal", "Vertical"},
                0
            ),
            colorPicker("desktop_widget.sysmon.color", "desktop-widget", "appearance", O::Shell, "primary"),
            colorPicker("desktop_widget.sysmon.color2", "desktop-widget", "appearance", O::Shell, "secondary"),
            colorPicker("desktop_widget.sysmon.highlight_color", "desktop-widget", "appearance", O::Shell, "error"),
            toggle("desktop_widget.sysmon.show_label", "desktop-widget", "content", O::Shell, true),
            range("desktop_widget.sysmon.label_min_width", "desktop-widget", "content", O::Shell, 0, 0, 200, 1, ""),
            toggle("desktop_widget.sysmon.shadow", "desktop-widget", "content", O::Shell, true),
            entry("desktop_widget.volume.glyph", "desktop-widget", "content", O::Shell, ""),
            colorPicker("desktop_widget.volume.fill_color", "desktop-widget", "appearance", O::Shell, "primary"),
            colorPicker(
                "desktop_widget.volume.track_color", "desktop-widget", "appearance", O::Shell, "on_surface_variant"
            ),
            toggle("desktop_widget.volume.show_device", "desktop-widget", "content", O::Shell, true),
            stepper("desktop_widget.volume.scroll_step", "desktop-widget", "content", O::Shell, 5, 1, 25, 1, ""),
            toggle("desktop_widget.volume.shadow", "desktop-widget", "content", O::Shell, true),
        }
    );
    return all;
  }
} // namespace pollen
