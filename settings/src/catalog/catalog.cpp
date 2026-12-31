#include "catalog/setting_fields.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/bluetooth.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/window_controls.h"
#include "util/string_utils.h"

#include <algorithm>
#include <format>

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
    if (page != "widget") {
      m_translationKey = "settings.schema." + i18n::keySegment(StringUtils::replaceAll(id, "[]", ""));
    }
  }

  std::string Setting::title() const { return widget ? widget->label : i18n::tr(m_translationKey + ".label"); }

  std::string Setting::description() const {
    if (widget) {
      return widget->description;
    }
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
    Setting fontFamily(std::string id, std::string page, std::string group, DesktopOwned owner) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontFamily, std::string{}};
    }

    Setting fontWeight(std::string id, std::string page, std::string group, DesktopOwned owner) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontWeight, 0};
    }
  } // namespace

  namespace {
    std::vector<Setting>& registry() {
      namespace fonts = desktop::ipc::fonts;
      static auto all = [] {
        std::vector<Setting> result;
        addPaletteSettings(result);
        result.insert(
            result.end(),
            {
                range("shell.corner_radius_scale", "appearance", "color-style", O::Shell, 10, "%")
                    .effect(Effect::Theme)
                    .desktopPercent()
                    .asEssential(),
                toggle("theme.pure_black_dark", "appearance", "color-style", O::Shell).effect(Effect::Theme),
                fontFamily(fonts::id(fonts::family), "appearance", "typography", O::Shell)
                    .effect(Effect::Font)
                    .asEssential(),
                fontFamily(fonts::id(fonts::monospace), "appearance", "typography", O::Shell)
                    .effect(Effect::Font)
                    .asEssential(),
                range(fonts::id(fonts::size), "appearance", "typography", O::Shell, 5, " × 0.1 pt")
                    .desktopTenths()
                    .effect(Effect::Font)
                    .asEssential(),
                entry("input.cursor.theme", "appearance", "cursor", O::Compositor, "")
                    .labels(ChoiceSource::CursorThemes)
                    .effect(Effect::Rebuild)
                    .asEssential(),
                stepper("input.cursor.size", "appearance", "cursor", O::Compositor, 24, 1, 512, 1, " px").asEssential(),
                choice(
                    "appearance.title_bar.mode", "decorations", "title-bar", O::Compositor,
                    {"On", "Negotiated", "Forced", "Off"}, 1
                )
                    .asEssential(),
                toggle(desktop::ipc::windowControls::id(), "decorations", "title-bar", O::Shell).effect(Effect::Chrome),
                choice(
                    "appearance.title_bar.button_position", "decorations", "title-bar", O::Compositor, {"Right", "Left"}
                )
                    .asEssential(),
                choice(
                    "appearance.title_bar.button_glyph", "decorations", "title-bar", O::Compositor,
                    {"Always", "Hover", "Never"}, 1
                ),
                choice(
                    "appearance.title_bar.title_align", "decorations", "title-bar", O::Compositor,
                    {"Left", "Center", "Right"}, 0
                ),
                range("appearance.border_width", "decorations", "window-frame", O::Compositor, 2, 0, 100, 1, " px"),
                range("appearance.drag_opacity", "decorations", "window-frame", O::Compositor, 75, 0, 100, 1, "%"),
                range("animation.dim_unfocused.dim", "decorations", "window-frame", O::Compositor, 0, 0, 100, 1, "%"),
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
                toggle("wallpaper.automation.enabled", "wallpaper", "slideshow", O::Shell).asEssential(),
                stepper("wallpaper.automation.interval_seconds", "wallpaper", "slideshow", O::Shell, 1, "s")
                    .showWhen("wallpaper.automation.enabled")
                    .asEssential(),
                segmented("wallpaper.automation.order", "wallpaper", "slideshow", O::Shell, {"Random", "Alphabetical"})
                    .showWhen("wallpaper.automation.enabled")
                    .desktopToken("Random", "random")
                    .desktopToken("Alphabetical", "alphabetical"),
                toggle("wallpaper.automation.pause_on_fullscreen", "wallpaper", "slideshow", O::Shell)
                    .showWhen("wallpaper.automation.enabled"),
                range("wallpaper.transition_duration", "wallpaper", "transitions", O::Shell, 100, " ms"),
                toggle("wallpaper.enabled", "wallpaper", "background", O::Shell),
            }
        );
        auto bar = inStorage(
            Storage::Bar,
            {
                list("bar.start", "bars", "widget-sections", O::Shell),
                list("bar.center", "bars", "widget-sections", O::Shell),
                list("bar.end", "bars", "widget-sections", O::Shell),
                toggle("bar.enabled", "bars", "behavior", O::Shell).asEssential(),
                segmented("bar.position", "bars", "behavior", O::Shell, {"Top", "Bottom", "Left", "Right"})
                    .desktopChoices()
                    .asEssential(),
                segmented("bar.auto_hide", "bars", "behavior", O::Shell, {"Off", "On", "Smart"})
                    .desktopChoices()
                    .asEssential(),
                stepper("bar.auto_hide_delay_ms", "bars", "behavior", O::Shell, 1000, "ms")
                    .showUnless("bar.auto_hide", std::string("Off")),
                toggle("bar.show_on_workspace_switch", "bars", "behavior", O::Shell)
                    .showUnless("bar.auto_hide", std::string("Off")),
                toggle("bar.reserve_space", "bars", "behavior", O::Shell),
                segmented(
                    "bar.layer", "bars", "behavior", O::Shell, {"Never", "With panels", "Always"},
                    "top overlay auto above games video"
                )
                    .desktopToken("Never", "top")
                    .desktopToken("With panels", "auto")
                    .desktopToken("Always", "overlay"),
                toggle(
                    std::format("bar.{}.click_through", desktop::ipc::kEmptySpace), "bars", "empty-space", O::Shell,
                    "dead zone mouse actions left right middle click scroll"
                ),
                range("bar.thickness", "bars", "layout-spacing", O::Shell, 1, " px")
                    .controlRange(10, 120)
                    .asEssential(),
                toggle("bar." + std::string(desktop::ipc::kFitContent), "bars", "layout-spacing", O::Shell),
                range("bar.scale", "bars", "layout-spacing", O::Shell, 5, "%"),
                length("bar.margin_ends", "bars", "layout-spacing", O::Shell),
                stepper("bar.margin_edge", "bars", "layout-spacing", O::Shell, 1, "px"),
                range("bar.padding", "bars", "layout-spacing", O::Shell, 1, " px").controlRange(0, 80),
                range("bar.widget_spacing", "bars", "layout-spacing", O::Shell, 1, " px").controlRange(0, 32),
                range("bar.radius", "bars", "shape", O::Shell, 1, " px").controlRange(0, 80).asEssential(),
                toggle("bar.concave_edge_corners", "bars", "shape", O::Shell),
                fontFamily("bar.font.family", "bars", "widget-defaults", O::Shell).inherit(fonts::id(fonts::family)),
                fontWeight("bar.font.weight", "bars", "widget-defaults", O::Shell).weightOf("bar.font.family"),
                toggle("bar.font.italic", "bars", "widget-defaults", O::Shell),
                range("bar.font.scale", "bars", "widget-defaults", O::Shell, 1, "%"),
                colorPicker("bar.color", "bars", "widget-defaults", O::Shell),
                colorPicker("bar.icon_color", "bars", "widget-defaults", O::Shell),
                toggle("bar.show_tooltip", "bars", "widget-defaults", O::Shell),
                toggle("bar.widget_background.enabled", "bars", "widget-backgrounds", O::Shell),
                range("bar.widget_background.thickness", "bars", "widget-backgrounds", O::Shell, 1, "%"),
                colorPicker("bar.widget_background.color", "bars", "widget-backgrounds", O::Shell),
                colorPicker("bar.widget_background.foreground", "bars", "widget-backgrounds", O::Shell),
                colorPicker("bar.widget_background.border_color", "bars", "widget-backgrounds", O::Shell),
                range("bar.widget_background.border_width", "bars", "widget-backgrounds", O::Shell, 50, " × 0.01 px"),
                optionalStepper("bar.widget_background.radius", "bars", "widget-backgrounds", O::Shell, " px"),
                range("bar.widget_background.padding", "bars", "widget-backgrounds", O::Shell, 1, " px"),
                range("bar.widget_background.opacity", "bars", "widget-backgrounds", O::Shell, 1, "%"),
            }
        );
        result.insert(result.end(), bar.begin(), bar.end());
        result.insert(
            result.end(),
            {

                toggle("desktop_icons.enabled", "desktop-icons", "desktop-icons", O::Shell).asEssential(),
                segmented(
                    "desktop_icons.size", "desktop-icons", "desktop-icons", O::Shell, {"Small", "Medium", "Large"}
                )
                    .desktopChoices()
                    .asEssential()
                    .showWhen("desktop_icons.enabled"),
                choice("desktop_icons.output", "desktop-icons", "desktop-icons", O::Shell, {""})
                    .labels(ChoiceSource::Outputs)
                    .asEssential()
                    .showWhen("desktop_icons.enabled"),
                toggle("desktop_icons.locked", "desktop-icons", "desktop-icons", O::Shell, "arrange drag move")
                    .showWhen("desktop_icons.enabled"),
                toggle("desktop_icons.insert_hint", "desktop-icons", "desktop-icons", O::Shell, "drag drop snap")
                    .showWhen("desktop_icons.enabled")
                    .showWhen("desktop_icons.locked", false),

                toggle(
                    "desktop_widgets.enabled", "desktop-widgets", "desktop-widgets", O::Shell,
                    "edit widgets widget editor"
                )
                    .asEssential(),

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
                range("appearance.corner_radius", "layout", "spacing", O::Compositor, 12, 0, 100, 2, " px")
                    .asEssential(),
                toggle("input.tiled_edge_resize", "layout", "window-behavior", O::Compositor, false),
                choice(
                    "layout.scrolling.center_focused", "layout", "scrolling-layout", O::Compositor,
                    {"On overflow", "Always", "Never"}, 2
                )
                    .showWhen("layout.mode", std::string("Scrolling")),
                range(
                    "layout.scrolling.default_extent_fraction", "layout", "scrolling-layout", O::Compositor, 50, 10,
                    400, 5, "%"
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
                    "output.workspace_axis", "workspaces", "per-monitor-setup", O::Compositor,
                    {"Vertical", "Horizontal"}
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

                choice(
                    "input.keyboard.layout", "keyboard", "layout", O::Compositor,
                    {"English (US)", "German", "French", "English (UK)"}
                )
                    .emptyAbsent()
                    .custom()
                    .asEssential(),
                toggle("input.keyboard.numlock_toggle", "keyboard", "layout", O::Compositor, false).asEssential(),
                entry("input.keyboard.variant", "keyboard", "layout", O::Compositor, ""),
                entry("input.keyboard.options", "keyboard", "layout", O::Compositor, ""),
                stepper(
                    "input.keyboard.repeat_delay", "keyboard", "key-repeat", O::Compositor, 600, 100, 1000, 50, " ms"
                )
                    .readRange(0, 10000),
                stepper("input.keyboard.repeat_rate", "keyboard", "key-repeat", O::Compositor, 25, 5, 60, 5, "/s")
                    .readRange(0, 1000),

                range("input.mouse.sensitivity", "pointer", "mouse", O::Compositor, 0, -100, 100, 10, "%")
                    .asEssential(),
                choice("input.mouse.accel_profile", "pointer", "mouse", O::Compositor, {"Adaptive", "Flat"}),
                toggle("input.mouse.natural_scroll", "pointer", "mouse", O::Compositor, false).asEssential(),
                toggle("input.mouse.left_handed", "pointer", "mouse", O::Compositor, false),
                toggle("input.touchpad.enabled", "touchpad", "touchpad", O::Compositor, true).asEssential(),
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
                stepper("output.scale", "displays", "selected-display", O::Compositor, 100, 25, 400, 5, "%")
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

                toggle("nightlight.enabled", "nightlight", "night-light", O::Shell).asEssential(),
                range("nightlight.temperature_night", "nightlight", "night-light", O::Shell, 100, " K")
                    .controlRange(2500, 6500)
                    .effect(Effect::Rebuild)
                    .showWhen("nightlight.enabled")
                    .asEssential(),
                range("nightlight.temperature_day", "nightlight", "night-light", O::Shell, 100, " K")
                    .controlRange(4000, 7500)
                    .effect(Effect::Rebuild)
                    .showWhen("nightlight.enabled"),
                toggle("nightlight.force", "nightlight", "night-light", O::Shell).showWhen("nightlight.enabled"),
                toggle("brightness.enable_ddcutil", "nightlight", "brightness", O::Shell),
                toggle("audio.enable_sounds", "sound", "desktop-sounds", O::Shell),

                entry(desktop::ipc::bluetooth::adapterSetting, "bluetooth", "general", O::Shell)
                    .unlisted()
                    .effect(Effect::Rebuild),
                toggle("bluetooth.connect_when_enabled", "bluetooth", "general", O::Shell).asEssential(),
                toggle("bluetooth.connection_notifications", "bluetooth", "general", O::Shell).asEssential(),

                toggle("idle.behavior.lock.enabled", "power", "when-idle", O::Shell).asEssential(),
                stepper("idle.behavior.lock.timeout", "power", "when-idle", O::Shell, 1, " min")
                    .controlRange(1, 60)
                    .desktopMinutes()
                    .showWhen("idle.behavior.lock.enabled")
                    .asEssential(),
                toggle("idle.behavior.screen-off.enabled", "power", "when-idle", O::Shell).asEssential(),
                stepper("idle.behavior.screen-off.timeout", "power", "when-idle", O::Shell, 1, " min")
                    .controlRange(1, 60)
                    .desktopMinutes()
                    .showWhen("idle.behavior.screen-off.enabled")
                    .asEssential(),
                toggle("lockscreen.lock_before_suspend", "power", "when-idle", O::Shell),

                appDefault(
                    "defaults.browser", "preferred-applications",
                    StringList{"x-scheme-handler/http", "x-scheme-handler/https"}, "http https web link"
                ),
                appDefault(
                    "defaults.email", "preferred-applications", StringList{"x-scheme-handler/mailto"}, "mailto mail"
                ),
                appDefault(
                    "defaults.file_manager", "preferred-applications", StringList{"inode/directory"},
                    "directory folders"
                ),
                appDefault("defaults.terminal", "preferred-applications", Terminal{}, "xdg-terminal-exec"),
                appDefault("defaults.text", "file-type-associations", StringList{"text/plain"}, "text editor"),
                appDefault(
                    "defaults.image", "file-type-associations", StringList{"image/png"}, "image picture photo png"
                ),
                appDefault("defaults.pdf", "file-type-associations", StringList{"application/pdf"}, "document pdf"),
                appDefault("defaults.video", "file-type-associations", StringList{"video/mp4"}, "movie video"),

                toggle("shell.clipboard_enabled", "clipboard", "clipboard", O::Shell),
                stepper("shell.clipboard_history_max_entries", "clipboard", "clipboard", O::Shell, 10)
                    .showWhen("shell.clipboard_enabled"),
                toggle("shell.clipboard_keep_from_closed_apps", "clipboard", "clipboard", O::Shell)
                    .showWhen("shell.clipboard_enabled"),
                toggle("shell.offline_mode", "privacy", "desktop-privacy", O::Shell),
                toggle("screencast.disable_dynamic_confirmation", "privacy", "desktop-privacy", O::Compositor, false),
                toggle("input.x11_input_allow", "privacy", "desktop-privacy", O::Compositor, false),

                range("accessibility.ui_scale", "accessibility", "readability", O::Shell, 5, "%")
                    .controlRange(75, 175)
                    .desktopPercent()
                    .asEssential(),
                toggle("accessibility.high_contrast", "accessibility", "readability", O::Shell)
                    .effect(Effect::Theme)
                    .asEssential(),
                toggle("accessibility.reduce_motion", "accessibility", "readability", O::Shell)
                    .storeIn(Storage::Motion)
                    .asEssential(),

                choice("shell.lang", kRegionTimePage, "language-region", O::Shell, {"", "en"})
                    .labels(ChoiceSource::Languages)
                    .effect(Effect::Language),
                entry("shell.time_format", kRegionTimePage, "date-time", O::Shell),
                segmented("weather.unit", "general", "weather", O::Shell, {"Celsius", "Fahrenheit"})
                    .desktopToken("Celsius", "metric")
                    .desktopToken("Fahrenheit", "imperial")
                    .asEssential(),
                toggle("appearance.blur.enabled", "effects", "blur", O::Compositor, true).asEssential(),
                toggle("appearance.blur.optimized", "effects", "blur", O::Compositor, true)
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.radius", "effects", "blur", O::Compositor, 5, 1, 12, 1, " px")
                    .readRange(0, 100)
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.passes", "effects", "blur", O::Compositor, 2, 1, 4, 1)
                    .readRange(0, 8)
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.saturation", "effects", "blur", O::Compositor, 110, 0, 200, 1, "%")
                    .showWhen("appearance.blur.enabled"),
                toggle("appearance.shadow.enabled", "effects", "shadow", O::Compositor, true).asEssential(),
                // Below 4 px the shadow turns into a hard edge.
                range("appearance.shadow.softness", "effects", "shadow", O::Compositor, 10, 4, 200, 1, " px")
                    .readRange(0, 200),
                toggle("shell.animation.enabled", "effects", "desktop-motion", O::Shell),
                range("shell.animation.speed", "effects", "desktop-motion", O::Shell, 10, "%")
                    .controlRange(10, 200)
                    .desktopPercent(),
                toggle("animation.enabled", "effects", "desktop-motion", O::Compositor, true),
                toggle("appearance.tab_bar.hide_when_single", "decorations", "tab-bar", O::Compositor, false),
                choice(
                    "appearance.tab_bar.position", "decorations", "tab-bar", O::Compositor,
                    {"Top", "Bottom", "Left", "Right"}, 0
                ),
                toggle("appearance.tab_bar.visible", "decorations", "tab-bar", O::Compositor, true),
                toggle("general.attach_modal_dialogs", "layout", "window-behavior", O::Compositor, true),
                toggle("general.focus_on_activate", "layout", "window-behavior", O::Compositor, false),
                list(kAutostart, "startup", "when-you-sign-in", O::Compositor, {}).effect(Effect::Rebuild),
                toggle("general.show_cheatsheet", "startup", "when-you-sign-in", O::Compositor, true),
                Setting(kEnvironment, "startup", "when-you-sign-in", O::Compositor, Control::List, VariableMap{})
                    .effect(Effect::Rebuild),
                toggle("general.xwayland", "startup", "compatibility", O::Compositor, true),
                toggle("input.cursor.hide_when_typing", "pointer", "cursor", O::Compositor, false),
                choice("input.keyboard.track_layout", "keyboard", "layout", O::Compositor, {"Global", "Window"}, 0),
                toggle("input.middle_click_paste", "pointer", "mouse", O::Compositor, true),
                toggle("input.tablet.enabled", "tablet", "tablet", O::Compositor, true),
                toggle("input.tablet.left_handed", "tablet", "tablet", O::Compositor, false),
                toggle("input.touch.enabled", "tablet", "touch", O::Compositor, true),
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
                choice(
                    "layout.master.position", "layout", "master-layout", O::Compositor, {"Left", "Right", "Center"}, 0
                )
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
  } // namespace

  const std::vector<Setting>& settings() { return registry(); }

  void defineSettings(const std::function<void(Setting&)>& define) { std::ranges::for_each(registry(), define); }
} // namespace pollen
