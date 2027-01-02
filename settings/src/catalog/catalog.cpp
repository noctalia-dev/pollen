#include "catalog/setting_fields.h"
#include "i18n/i18n.h"
#include "ipc/lock.h"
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
    Setting fontFamily(std::string id, std::string page, std::string group, Owner owner) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontFamily, std::string{}};
    }

    Setting fontWeight(std::string id, std::string page, std::string group, Owner owner) {
      return {std::move(id), std::move(page), std::move(group), owner, Control::FontWeight, 0};
    }
  } // namespace

  namespace {
    std::vector<Setting>& registry() {
      namespace fonts = desktop::ipc::fonts;
      namespace radii = desktop::ipc::bar_radius;
      static auto all = [] {
        std::vector<Setting> result;
        addPaletteSettings(result);
        result.insert(
            result.end(),
            {
                range("shell.corner_radius_scale", "appearance", "color-style", Owner::Shell, 10, "%")
                    .effect(Effect::Theme)
                    .desktopPercent()
                    .asEssential(),
                toggle("theme.pure_black_dark", "appearance", "color-style", Owner::Shell).effect(Effect::Theme),
                fontFamily(fonts::id(fonts::family), "appearance", "typography", Owner::Shell)
                    .effect(Effect::Font)
                    .asEssential(),
                fontFamily(fonts::id(fonts::monospace), "appearance", "typography", Owner::Shell)
                    .effect(Effect::Font)
                    .asEssential(),
                range(fonts::id(fonts::size), "appearance", "typography", Owner::Shell, 5, " × 0.1 pt")
                    .desktopTenths()
                    .effect(Effect::Font)
                    .asEssential(),
                entry("input.cursor.theme", "appearance", "cursor", Owner::Compositor)
                    .labels(ChoiceSource::CursorThemes)
                    .effect(Effect::Rebuild)
                    .asEssential(),
                stepper("input.cursor.size", "appearance", "cursor", Owner::Compositor, 1, " px").asEssential(),
                choice(
                    "appearance.title_bar.mode", "decorations", "title-bar", Owner::Compositor,
                    {"On", "Negotiated", "Forced", "Off"}
                )
                    .asEssential(),
                toggle(desktop::ipc::windowControls::id(), "decorations", "title-bar", Owner::Shell)
                    .effect(Effect::Chrome),
                choice(
                    "appearance.title_bar.button_position", "decorations", "title-bar", Owner::Compositor,
                    {"Right", "Left"}
                )
                    .asEssential(),
                choice(
                    "appearance.title_bar.button_glyph", "decorations", "title-bar", Owner::Compositor,
                    {"Always", "Hover", "Never"}
                ),
                choice(
                    "appearance.title_bar.title_align", "decorations", "title-bar", Owner::Compositor,
                    {"Left", "Center", "Right"}
                ),
                range("appearance.border_width", "decorations", "window-frame", Owner::Compositor, 1, " px"),
                range("appearance.drag_opacity", "decorations", "window-frame", Owner::Compositor, 1, "%"),
                range("animation.dim_unfocused.dim", "decorations", "window-frame", Owner::Compositor, 1, "%"),
                segmented(
                    "wallpaper.fill_mode", "wallpaper", "background", Owner::Shell,
                    {"Crop", "Fit", "Center", "Stretch", "Repeat", "Span"}
                )
                    .desktopToken("Crop", "crop")
                    .desktopToken("Fit", "fit")
                    .desktopToken("Center", "center")
                    .desktopToken("Stretch", "stretch")
                    .desktopToken("Repeat", "repeat")
                    .desktopToken("Span", "span")
                    .asEssential(),
                toggle("wallpaper.automation.enabled", "wallpaper", "slideshow", Owner::Shell).asEssential(),
                stepper("wallpaper.automation.interval_seconds", "wallpaper", "slideshow", Owner::Shell, 1, "s")
                    .showWhen("wallpaper.automation.enabled")
                    .asEssential(),
                segmented(
                    "wallpaper.automation.order", "wallpaper", "slideshow", Owner::Shell, {"Random", "Alphabetical"}
                )
                    .showWhen("wallpaper.automation.enabled")
                    .desktopToken("Random", "random")
                    .desktopToken("Alphabetical", "alphabetical"),
                toggle("wallpaper.automation.pause_on_fullscreen", "wallpaper", "slideshow", Owner::Shell)
                    .showWhen("wallpaper.automation.enabled"),
                range("wallpaper.transition_duration", "wallpaper", "transitions", Owner::Shell, 100, " ms"),
                toggle("wallpaper.enabled", "wallpaper", "background", Owner::Shell),
            }
        );
        const auto barRadius = std::format("bar.{}", radii::all);
        const auto corner = [&](std::string_view key) {
          return optionalStepper(std::format("bar.{}", key), "bars", "shape", Owner::Shell, " px").inherit(barRadius);
        };
        auto bar = inStorage(
            Storage::Bar,
            {
                list("bar.start", "bars", "widget-sections", Owner::Shell),
                list("bar.center", "bars", "widget-sections", Owner::Shell),
                list("bar.end", "bars", "widget-sections", Owner::Shell),
                toggle("bar.enabled", "bars", "behavior", Owner::Shell).asEssential(),
                segmented("bar.position", "bars", "behavior", Owner::Shell, {"Top", "Bottom", "Left", "Right"})
                    .desktopChoices()
                    .asEssential(),
                segmented("bar.auto_hide", "bars", "behavior", Owner::Shell, {"Off", "On", "Smart"})
                    .desktopChoices()
                    .asEssential(),
                stepper("bar.auto_hide_delay_ms", "bars", "behavior", Owner::Shell, 1000, "ms")
                    .showUnless("bar.auto_hide", std::string("Off")),
                toggle("bar.show_on_workspace_switch", "bars", "behavior", Owner::Shell)
                    .showUnless("bar.auto_hide", std::string("Off")),
                toggle("bar.reserve_space", "bars", "behavior", Owner::Shell),
                segmented(
                    "bar.layer", "bars", "behavior", Owner::Shell, {"Never", "With panels", "Always"},
                    "top overlay auto above games video"
                )
                    .desktopToken("Never", "top")
                    .desktopToken("With panels", "auto")
                    .desktopToken("Always", "overlay"),
                toggle(
                    std::format("bar.{}.click_through", desktop::ipc::kEmptySpace), "bars", "empty-space", Owner::Shell,
                    "dead zone mouse actions left right middle click scroll"
                ),
                range("bar.thickness", "bars", "layout-spacing", Owner::Shell, 1, " px").asEssential(),
                toggle("bar." + std::string(desktop::ipc::kFitContent), "bars", "layout-spacing", Owner::Shell),
                range("bar.scale", "bars", "layout-spacing", Owner::Shell, 5, "%"),
                length("bar.margin_ends", "bars", "layout-spacing", Owner::Shell),
                stepper("bar.margin_edge", "bars", "layout-spacing", Owner::Shell, 1, "px"),
                range("bar.padding", "bars", "layout-spacing", Owner::Shell, 1, " px"),
                range("bar.widget_spacing", "bars", "layout-spacing", Owner::Shell, 1, " px"),
                optionalStepper(barRadius, "bars", "shape", Owner::Shell, " px").asEssential(),
                corner(radii::topLeft),
                corner(radii::topRight),
                corner(radii::bottomLeft),
                corner(radii::bottomRight),
                toggle("bar.concave_edge_corners", "bars", "shape", Owner::Shell),
                fontFamily("bar.font.family", "bars", "widget-defaults", Owner::Shell)
                    .inherit(fonts::id(fonts::family)),
                fontWeight("bar.font.weight", "bars", "widget-defaults", Owner::Shell).weightOf("bar.font.family"),
                toggle("bar.font.italic", "bars", "widget-defaults", Owner::Shell),
                range("bar.font.scale", "bars", "widget-defaults", Owner::Shell, 1, "%"),
                colorPicker("bar.color", "bars", "widget-defaults", Owner::Shell),
                colorPicker("bar.icon_color", "bars", "widget-defaults", Owner::Shell),
                toggle("bar.show_tooltip", "bars", "widget-defaults", Owner::Shell),
                toggle("bar.widget_background.enabled", "bars", "widget-backgrounds", Owner::Shell),
                range("bar.widget_background.thickness", "bars", "widget-backgrounds", Owner::Shell, 1, "%"),
                colorPicker("bar.widget_background.color", "bars", "widget-backgrounds", Owner::Shell),
                colorPicker("bar.widget_background.foreground", "bars", "widget-backgrounds", Owner::Shell),
                colorPicker("bar.widget_background.border_color", "bars", "widget-backgrounds", Owner::Shell),
                range(
                    "bar.widget_background.border_width", "bars", "widget-backgrounds", Owner::Shell, 50, " × 0.01 px"
                ),
                optionalStepper("bar.widget_background.radius", "bars", "widget-backgrounds", Owner::Shell, " px"),
                range("bar.widget_background.padding", "bars", "widget-backgrounds", Owner::Shell, 1, " px"),
                range("bar.widget_background.opacity", "bars", "widget-backgrounds", Owner::Shell, 1, "%"),
            }
        );
        result.insert(result.end(), bar.begin(), bar.end());
        result.insert(
            result.end(),
            {

                toggle("desktop_icons.enabled", "desktop-widgets", "desktop-icons", Owner::Shell).asEssential(),
                segmented(
                    "desktop_icons.size", "desktop-widgets", "desktop-icons", Owner::Shell, {"Small", "Medium", "Large"}
                )
                    .desktopChoices()
                    .asEssential()
                    .showWhen("desktop_icons.enabled"),
                choice("desktop_icons.output", "desktop-widgets", "desktop-icons", Owner::Shell, {""})
                    .labels(ChoiceSource::Outputs)
                    .showWhen("desktop_icons.enabled"),
                toggle("desktop_icons.locked", "desktop-widgets", "desktop-icons", Owner::Shell, "arrange drag move")
                    .showWhen("desktop_icons.enabled"),
                toggle("desktop_icons.insert_hint", "desktop-widgets", "desktop-icons", Owner::Shell, "drag drop snap")
                    .showWhen("desktop_icons.enabled")
                    .showWhen("desktop_icons.locked", false),

                toggle(
                    "desktop_widgets.enabled", "desktop-widgets", "desktop-widgets", Owner::Shell,
                    "edit widgets widget editor"
                )
                    .asEssential(),

                choice(
                    "layout.mode", "layout", "default-layout", Owner::Compositor,
                    {"Stacking", "Scrolling", "Dwindle", "Master"}, "tiling tiled floating split layout arrangement"
                )
                    .effect(Effect::Rebuild)
                    .unlisted()
                    .asEssential(),
                range("layout.gap", "layout", "spacing", Owner::Compositor, 2, " px").asEssential(),
                range("appearance.corner_radius", "layout", "spacing", Owner::Compositor, 2, " px").asEssential(),
                toggle("input.tiled_edge_resize", "layout", "window-behavior", Owner::Compositor),
                choice(
                    "layout.scrolling.center_focused", "layout", "scrolling-layout", Owner::Compositor,
                    {"On overflow", "Always", "Never"}
                )
                    .showWhen("layout.mode", std::string("Scrolling")),
                optionalStepper(
                    "layout.scrolling.default_extent_fraction", "layout", "scrolling-layout", Owner::Compositor, "%"
                )
                    .scale(100)
                    .showWhen("layout.mode", std::string("Scrolling")),
                choice(
                    "layout.tabs.new_tab_position", "decorations", "tabbed-windows", Owner::Compositor,
                    {"After active", "End"}
                ),

                choice(
                    "output.workspaces", "workspaces", "per-monitor-setup", Owner::Compositor,
                    {"Dynamic", "Fixed count", "Named", "Global"}
                )
                    .storeIn(Storage::Output),
                stepper("output.min_workspaces", "workspaces", "per-monitor-setup", Owner::Compositor, 1)
                    .showWhen("output.workspaces", std::string("Dynamic"))
                    .storeIn(Storage::Output),
                stepper("output.workspaces.count", "workspaces", "per-monitor-setup", Owner::Compositor, 1)
                    .whenUnset(4)
                    .describedBy("output.workspaces")
                    .showWhen("output.workspaces", std::string("Fixed count"))
                    .storeIn(Storage::Output),
                list("output.workspaces.names", "workspaces", "per-monitor-setup", Owner::Compositor)
                    .guiOnly()
                    .showWhen("output.workspaces", std::string("Named"))
                    .storeIn(Storage::Output),
                choice(
                    "output.workspace_axis", "workspaces", "per-monitor-setup", Owner::Compositor,
                    {"Vertical", "Horizontal"}
                )
                    .storeIn(Storage::Output),
                toggle("output.cyclic_workspaces", "workspaces", "per-monitor-setup", Owner::Compositor)
                    .storeIn(Storage::Output),
                toggle("workspaces.back_and_forth", "workspaces", "workspace-behavior", Owner::Compositor),
                toggle("workspaces.empty_above", "workspaces", "workspace-behavior", Owner::Compositor),
                choice(
                    "output.layout.mode", "workspaces", "per-monitor-setup", Owner::Compositor,
                    {"Inherit default", "Stacking", "Scrolling", "Dwindle", "Master"}
                )
                    .storeIn(Storage::Output),

                choice(
                    "input.keyboard.layout", "keyboard", "layout", Owner::Compositor,
                    {"English (US)", "German", "French", "English (UK)"}
                )
                    .emptyAbsent()
                    .custom()
                    .asEssential(),
                toggle("input.keyboard.numlock_toggle", "keyboard", "layout", Owner::Compositor).asEssential(),
                entry("input.keyboard.variant", "keyboard", "layout", Owner::Compositor),
                entry("input.keyboard.options", "keyboard", "layout", Owner::Compositor),
                stepper("input.keyboard.repeat_delay", "keyboard", "key-repeat", Owner::Compositor, 50, " ms"),
                stepper("input.keyboard.repeat_rate", "keyboard", "key-repeat", Owner::Compositor, 5, "/s"),

                range("input.mouse.sensitivity", "pointer", "mouse", Owner::Compositor, 10, "%").asEssential(),
                choice(
                    "input.mouse.accel_profile", "pointer", "mouse", Owner::Compositor,
                    {"Device default", "Adaptive", "Flat"}
                ),
                choice("input.mouse.natural_scroll", "pointer", "mouse", Owner::Compositor, deviceDefault)
                    .asEssential(),
                choice("input.mouse.left_handed", "pointer", "mouse", Owner::Compositor, deviceDefault),
                toggle("input.touchpad.enabled", "touchpad", "touchpad", Owner::Compositor).asEssential(),
                toggle("input.touchpad.tap", "touchpad", "touchpad", Owner::Compositor)
                    .showWhen("input.touchpad.enabled")
                    .asEssential(),
                choice("input.touchpad.natural_scroll", "touchpad", "touchpad", Owner::Compositor, deviceDefault)
                    .showWhen("input.touchpad.enabled")
                    .asEssential(),
                choice("input.touchpad.disable_while_typing", "touchpad", "touchpad", Owner::Compositor, deviceDefault)
                    .showWhen("input.touchpad.enabled"),
                choice("input.focus.follows_mouse", "pointer", "focus", Owner::Compositor, {"Off", "Sloppy", "Always"}),
                toggle("input.focus.hover_raises", "pointer", "focus", Owner::Compositor)
                    .showUnless("input.focus.follows_mouse", std::string("Off")),
                stepper("input.focus.hover_raise_delay_ms", "pointer", "focus", Owner::Compositor, 50, " ms")
                    .showUnless("input.focus.follows_mouse", std::string("Off"))
                    .showWhen("input.focus.hover_raises"),
                choice("input.tablet.map_to_output", "tablet", "tablet", Owner::Compositor, outputChoices)
                    .emptyAbsent()
                    .labels(ChoiceSource::Outputs),
                choice("input.touch.map_to_output", "tablet", "touch", Owner::Compositor, outputChoices)
                    .emptyAbsent()
                    .labels(ChoiceSource::Outputs),

                toggle("output.enabled", "displays", "selected-display", Owner::Compositor).storeIn(Storage::Output),
                choice("output.mode", "displays", "selected-display", Owner::Compositor, {"Automatic"})
                    .showWhen("output.enabled")
                    .labels(ChoiceSource::DisplayModes)
                    .storeIn(Storage::Output),
                choice("output.refresh", "displays", "selected-display", Owner::Compositor, {"Automatic"})
                    .guiOnly()
                    .showWhen("output.enabled")
                    .labels(ChoiceSource::DisplayModes)
                    .storeIn(Storage::Output),
                stepper("output.scale", "displays", "selected-display", Owner::Compositor, 5, "%")
                    .whenUnset(100)
                    .showWhen("output.enabled")
                    .storeIn(Storage::Output),
                choice(
                    "output.transform", "displays", "selected-display", Owner::Compositor,
                    {"Landscape", "Rotate 90°", "Rotate 180°", "Rotate 270°", "Mirrored", "Mirror and rotate 90°",
                     "Mirror and rotate 180°", "Mirror and rotate 270°"}
                )
                    .whenUnset(std::string("Landscape"))
                    .showWhen("output.enabled")
                    .storeIn(Storage::Output),
                choice(
                    "output.vrr", "displays", "display-features", Owner::Compositor,
                    {"Off", "Fullscreen", "Always", "Any fullscreen"}
                )
                    .token("Off", std::string("disabled"))
                    .showWhen("output.enabled")
                    .storeIn(Storage::Output),
                choice(
                    "output.hdr", "displays", "display-features", Owner::Compositor,
                    {"Auto", "Off", "On", "Fullscreen"}, "hdr color monitor"
                )
                    .showWhen("output.enabled")
                    .storeIn(Storage::Output),

                toggle("nightlight.enabled", "nightlight", "night-light", Owner::Shell).asEssential(),
                range("nightlight.temperature_night", "nightlight", "night-light", Owner::Shell, 100, " K")
                    .effect(Effect::Rebuild)
                    .showWhen("nightlight.enabled")
                    .asEssential(),
                range("nightlight.temperature_day", "nightlight", "night-light", Owner::Shell, 100, " K")
                    .effect(Effect::Rebuild)
                    .showWhen("nightlight.enabled"),
                toggle("nightlight.force", "nightlight", "night-light", Owner::Shell).showWhen("nightlight.enabled"),
                toggle("brightness.enable_ddcutil", "nightlight", "brightness", Owner::Shell),
                toggle("audio.enable_sounds", "sound", "desktop-sounds", Owner::Shell),

                entry(desktop::ipc::bluetooth::adapterSetting, "bluetooth", "general", Owner::Shell)
                    .unlisted()
                    .effect(Effect::Rebuild),
                toggle("bluetooth.connect_when_enabled", "bluetooth", "general", Owner::Shell).asEssential(),
                toggle("bluetooth.connection_notifications", "bluetooth", "general", Owner::Shell).asEssential(),

                toggle("idle.behavior.lock.enabled", "power", "when-idle", Owner::Shell).asEssential(),
                stepper("idle.behavior.lock.timeout", "power", "when-idle", Owner::Shell, 1, " min")
                    .desktopMinutes()
                    .showWhen("idle.behavior.lock.enabled")
                    .asEssential(),
                toggle("idle.behavior.screen-off.enabled", "power", "when-idle", Owner::Shell).asEssential(),
                stepper("idle.behavior.screen-off.timeout", "power", "when-idle", Owner::Shell, 1, " min")
                    .desktopMinutes()
                    .showWhen("idle.behavior.screen-off.enabled")
                    .asEssential(),
                choice(
                    lock::outputSetting, "login", "appearance", Owner::Compositor, {""},
                    "lock screen greeter primary monitor focus keyboard"
                )
                    .labels(ChoiceSource::Outputs),
                toggle("lockscreen.lock_before_suspend", "power", "when-idle", Owner::Shell),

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

                toggle("shell.clipboard_enabled", "clipboard", "clipboard", Owner::Shell),
                stepper("shell.clipboard_history_max_entries", "clipboard", "clipboard", Owner::Shell, 10)
                    .showWhen("shell.clipboard_enabled"),
                toggle("shell.clipboard_keep_from_closed_apps", "clipboard", "clipboard", Owner::Shell)
                    .showWhen("shell.clipboard_enabled"),
                toggle("shell.offline_mode", "privacy", "desktop-privacy", Owner::Shell),
                toggle("screencast.disable_dynamic_confirmation", "privacy", "desktop-privacy", Owner::Compositor),
                toggle("input.x11_input_allow", "privacy", "desktop-privacy", Owner::Compositor),

                range("accessibility.ui_scale", "accessibility", "readability", Owner::Shell, 5, "%")
                    .desktopPercent()
                    .effect(Effect::Chrome)
                    .asEssential(),
                toggle("accessibility.high_contrast", "accessibility", "readability", Owner::Shell)
                    .effect(Effect::Theme)
                    .asEssential(),
                toggle("accessibility.reduce_motion", "accessibility", "readability", Owner::Shell)
                    .storeIn(Storage::Motion)
                    .asEssential(),

                choice("shell.lang", kRegionTimePage, "language-region", Owner::Shell, {"", "en"})
                    .labels(ChoiceSource::Languages)
                    .effect(Effect::Language),
                entry("shell.time_format", kRegionTimePage, "date-time", Owner::Shell),
                segmented("weather.unit", "general", "weather", Owner::Shell, {"Celsius", "Fahrenheit"})
                    .desktopToken("Celsius", "metric")
                    .desktopToken("Fahrenheit", "imperial")
                    .asEssential(),
                toggle("appearance.blur.enabled", "effects", "blur", Owner::Compositor).asEssential(),
                toggle("appearance.blur.optimized", "effects", "blur", Owner::Compositor)
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.radius", "effects", "blur", Owner::Compositor, 1, " px")
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.passes", "effects", "blur", Owner::Compositor, 1)
                    .showWhen("appearance.blur.enabled"),
                range("appearance.blur.saturation", "effects", "blur", Owner::Compositor, 1, "%")
                    .showWhen("appearance.blur.enabled"),
                toggle("appearance.shadow.enabled", "effects", "shadow", Owner::Compositor).asEssential(),
                // Below 4 px the shadow turns into a hard edge.
                range("appearance.shadow.softness", "effects", "shadow", Owner::Compositor, 1, " px"),
                toggle("shell.animation.enabled", "effects", "desktop-motion", Owner::Shell),
                range("shell.animation.speed", "effects", "desktop-motion", Owner::Shell, 10, "%").desktopPercent(),
                toggle("animation.enabled", "effects", "desktop-motion", Owner::Compositor),
                toggle("appearance.tab_bar.hide_when_single", "decorations", "tab-bar", Owner::Compositor),
                choice(
                    "appearance.tab_bar.position", "decorations", "tab-bar", Owner::Compositor,
                    {"Top", "Bottom", "Left", "Right"}
                ),
                toggle("appearance.tab_bar.visible", "decorations", "tab-bar", Owner::Compositor),
                toggle("general.attach_modal_dialogs", "layout", "window-behavior", Owner::Compositor),
                toggle("general.focus_on_activate", "layout", "window-behavior", Owner::Compositor),
                list(kAutostart, "startup", "when-you-sign-in", Owner::Compositor).effect(Effect::Rebuild),
                toggle("general.show_cheatsheet", "startup", "when-you-sign-in", Owner::Compositor),
                Setting(kEnvironment, "startup", "when-you-sign-in", Owner::Compositor, Control::List, VariableMap{})
                    .effect(Effect::Rebuild),
                toggle("general.xwayland", "startup", "compatibility", Owner::Compositor),
                toggle("input.cursor.hide_when_typing", "pointer", "cursor", Owner::Compositor),
                choice("input.keyboard.track_layout", "keyboard", "layout", Owner::Compositor, {"Global", "Window"}),
                toggle("input.middle_click_paste", "pointer", "mouse", Owner::Compositor),
                toggle("input.tablet.enabled", "tablet", "tablet", Owner::Compositor),
                toggle("input.tablet.left_handed", "tablet", "tablet", Owner::Compositor),
                toggle("input.touch.enabled", "tablet", "touch", Owner::Compositor),
                choice(
                    "input.touchpad.gestures.four_finger.down", "gestures", "four-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.four_finger.left", "gestures", "four-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.four_finger.right", "gestures", "four-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.four_finger.up", "gestures", "four-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.three_finger.down", "gestures", "three-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.three_finger.left", "gestures", "three-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.three_finger.right", "gestures", "three-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                choice(
                    "input.touchpad.gestures.three_finger.up", "gestures", "three-finger-swipes", Owner::Compositor,
                    {"None", "Workspaces", "Workspace overview", "Window overview"}
                ),
                toggle("layout.dwindle.new_toward_cursor", "layout", "dwindle-layout", Owner::Compositor)
                    .showWhen("layout.mode", std::string("Dwindle")),
                toggle("layout.dwindle.preserve_split", "layout", "dwindle-layout", Owner::Compositor)
                    .showWhen("layout.mode", std::string("Dwindle")),
                range("layout.master.default_width_fraction", "layout", "master-layout", Owner::Compositor, 1, "%")
                    .scale(100)
                    .showWhen("layout.mode", std::string("Master")),
                toggle("layout.master.new_becomes_master", "layout", "master-layout", Owner::Compositor)
                    .showWhen("layout.mode", std::string("Master")),
                toggle("layout.master.new_on_top", "layout", "master-layout", Owner::Compositor)
                    .showWhen("layout.mode", std::string("Master")),
                choice(
                    "layout.master.position", "layout", "master-layout", Owner::Compositor, {"Left", "Right", "Center"}
                )
                    .showWhen("layout.mode", std::string("Master")),
                toggle("layout.stacking.drop_zones", "layout", "stacking-layout", Owner::Compositor)
                    .showWhen("layout.mode", std::string("Stacking"))
                    .asEssential(),
                toggle("layout.tabs.middle_click_closes", "decorations", "tabbed-windows", Owner::Compositor),
                toggle("layout.tabs.scroll_switches_tabs", "decorations", "tabbed-windows", Owner::Compositor),
                toggle("overview.background_blur", "overview", "workspace-overview", Owner::Compositor),
                toggle("overview.shortcuts", "overview", "workspace-overview", Owner::Compositor),
                toggle("overview.spread.all_outputs", "overview", "window-spread", Owner::Compositor),
                toggle("overview.spread.all_workspaces", "overview", "window-spread", Owner::Compositor),
                toggle("overview.workspace_wallpaper", "overview", "workspace-overview", Owner::Compositor),
                range("overview.zoom", "overview", "workspace-overview", Owner::Compositor, 1, "%"),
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
