#include "backends/desktop/store.h"
#include "catalog/setting_fields.h"
#include "i18n/i18n.h"
#include "util/string_utils.h"

namespace pollen {
  using namespace fields;

  Setting::Setting(std::string key, std::string pageId, std::string groupId, Owner ownedBy, Control kind, Value value)
      : id(std::move(key)), page(std::move(pageId)), group(std::move(groupId)), owner(ownedBy), control(kind),
        initial(std::move(value)), storage(ownedBy == Owner::Compositor ? Storage::Compositor : Storage::Local) {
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
      std::vector<Setting> result{
          segmented("theme.mode", "appearance", "color-style", O::Shell, {"Dark", "Light", "Automatic"})
              .effect(Effect::Theme)
              .desktopToken("Dark", "dark")
              .desktopToken("Light", "light")
              .desktopToken("Automatic", "auto"),
          segmented(
              "theme.source", "appearance", "color-style", O::Shell,
              {"Built-in", "From wallpaper", "Community", "Custom"}, 0, "theme accent colors scheme"
          )
              .desktopToken("Built-in", "builtin")
              .desktopToken("From wallpaper", "wallpaper")
              .desktopToken("Community", "community")
              .desktopToken("Custom", "custom"),
          choice(
              "theme.builtin", "appearance", "color-style", O::Shell,
              [] {
                if (auto names = desktop::Store().paletteNames(); names && !names->empty()) {
                  return *names;
                }
                return StringList{"Pollen"};
              }()
          )
              .showWhen("theme.source", std::string("Built-in"))
              .labels(ChoiceSource::Verbatim)
              .desktopSync(),
          range("shell.corner_radius_scale", "appearance", "color-style", O::Shell, 100, 0, 200, 10, "%")
              .desktopPercent(),
          fontFamily("shell.font_family", "appearance", "typography", O::Shell, "Inter")
              .effect(Effect::Font)
              .emptyLabel("settings.options.system-default")
              .desktopSync(),
          range("accessibility.font_scale", "appearance", "typography", O::Shell, 100, 75, 175, 5, "%")
              .desktopPercent(),
          choice(
              "appearance.title_bar.mode", "decorations", "title-bar", O::Compositor,
              {"On", "Negotiated", "Forced", "Off"}, 1
          ),
          choice("appearance.title_bar.button_position", "decorations", "title-bar", O::Compositor, {"Right", "Left"}),
          toggle("theme.templates.enable_builtin_templates", "appearance", "app-integration", O::Shell, true)
              .desktopSync(),
          toggle("theme.pure_black_dark", "appearance", "color-style", O::Shell, false).desktopSync(),

          toggle("wallpaper.enabled", "wallpaper", "background", O::Shell, true).desktopSync(),
          // TODO: fake data. Sample wallpaper names; list the user's wallpapers instead.
          choice(
              "wallpaper.default.path", "wallpaper", "background", O::Shell,
              {"Amber dunes", "Verdant hills", "Blue hour", "Solid color"}
          ),
          segmented(
              "wallpaper.fill_mode", "wallpaper", "background", O::Shell,
              {"Crop", "Fit", "Center", "Stretch", "Repeat", "Span"}
          )
              .desktopToken("Crop", "crop")
              .desktopToken("Fit", "fit")
              .desktopToken("Center", "center")
              .desktopToken("Stretch", "stretch")
              .desktopToken("Repeat", "repeat")
              .desktopToken("Span", "span"),
          toggle("wallpaper.automation.enabled", "wallpaper", "slideshow", O::Shell, false).desktopSync(),
          stepper("wallpaper.automation.interval_seconds", "wallpaper", "slideshow", O::Shell, 1800, 1, 86400, 1, "s")
              .showWhen("wallpaper.automation.enabled")
              .desktopSync(),
          segmented("wallpaper.automation.order", "wallpaper", "slideshow", O::Shell, {"Random", "Alphabetical"})
              .showWhen("wallpaper.automation.enabled")
              .desktopToken("Random", "random")
              .desktopToken("Alphabetical", "alphabetical"),
          range("wallpaper.transition_duration", "wallpaper", "transitions", O::Shell, 1500, 0, 3000, 100, " ms")
              .desktopSync(),

      };
      result.append_range(inStorage(
          Storage::Bar,
          {
              toggle("bar.enabled", "bars", "behavior", O::Shell, true),
              segmented("bar.position", "bars", "behavior", O::Shell, {"Top", "Bottom", "Left", "Right"}, 0),
              segmented("bar.auto_hide_mode", "bars", "behavior", O::Shell, {"Off", "On", "Smart"}, 0),
              stepper("bar.auto_hide_delay_ms", "bars", "behavior", O::Shell, 0, 0, 600000, 1000, "ms")
                  .showWhen("bar.auto_hide_mode", std::string("On")),
              toggle("bar.show_on_workspace_switch", "bars", "behavior", O::Shell, true)
                  .showUnless("bar.auto_hide_mode", std::string("Off")),
              toggle("bar.reserve_space", "bars", "behavior", O::Shell, true),
              toggle("bar.auto_hide_reserve_space", "bars", "behavior", O::Shell, false)
                  .showUnless("bar.auto_hide_mode", std::string("Off")),
              segmented("bar.layer", "bars", "behavior", O::Shell, {"Top", "Overlay", "Auto"}, 0),
              toggle("bar.dead_zone.click_through", "bars", "behavior", O::Shell, false),
              range("bar.thickness", "bars", "layout-spacing", O::Shell, 34, 10, 120, 1, " px"),
              range("bar.scale", "bars", "layout-spacing", O::Shell, 100, 50, 400, 5, "%"),
              length("bar.margin_ends", "bars", "layout-spacing", O::Shell, 100),
              stepper("bar.margin_edge", "bars", "layout-spacing", O::Shell, 0, 0, 4096, 1, "px"),
              stepper("bar.margin_opposite_edge", "bars", "layout-spacing", O::Shell, 0, 0, 4096, 1, "px"),
              range("bar.padding", "bars", "layout-spacing", O::Shell, 14, 0, 80, 1, " px"),
              range("bar.widget_spacing", "bars", "layout-spacing", O::Shell, 6, 0, 32, 1, " px"),
              range("bar.radius", "bars", "shape", O::Shell, 12, 0, 80, 1, " px"),
              range("bar.radius_top_left", "bars", "shape", O::Shell, 12, 0, 80, 1, " px"),
              range("bar.radius_top_right", "bars", "shape", O::Shell, 12, 0, 80, 1, " px"),
              range("bar.radius_bottom_left", "bars", "shape", O::Shell, 12, 0, 80, 1, " px"),
              range("bar.radius_bottom_right", "bars", "shape", O::Shell, 12, 0, 80, 1, " px"),
              toggle("bar.concave_edge_corners", "bars", "shape", O::Shell, true),
              colorPicker("bar.border", "bars", "shape", O::Shell, "outline_variant"),
              range("bar.border_width", "bars", "shape", O::Shell, 0, 0, 200, 5, " × 0.1 px"),
              range("bar.background_opacity", "bars", "effects", O::Shell, 100, 0, 100, 1, "%"),
              toggle("bar.compositor_blur", "bars", "effects", O::Shell, true),
              toggle("bar.shadow", "bars", "effects", O::Shell, true),
              toggle("bar.contact_shadow", "bars", "effects", O::Shell, false),
              stepper("bar.panel_overlap", "bars", "effects", O::Shell, 1, -2, 3, 1, "px"),
              fontFamily("bar.font_family", "bars", "widget-defaults", O::Shell, "").inherit("shell.font_family"),
              fontWeight("bar.font_weight", "bars", "widget-defaults", O::Shell, 500).weightOf("bar.font_family"),
              range("bar.font_scale", "bars", "widget-defaults", O::Shell, 100, 20, 250, 1, "%"),
              colorPicker("bar.color", "bars", "widget-defaults", O::Shell, "on_surface"),
              colorPicker("bar.icon_color", "bars", "widget-defaults", O::Shell, "on_surface"),
              toggle("bar.hover_highlight", "bars", "widget-defaults", O::Shell, true),
              toggle("bar.show_tooltip", "bars", "widget-defaults", O::Shell, true),
              toggle("bar.capsule", "bars", "widget-defaults", O::Shell, false),
              range("bar.capsule_thickness", "bars", "widget-defaults", O::Shell, 76, 10, 100, 1, "%")
                  .showWhen("bar.capsule"),
              optionalStepper("bar.capsule_radius", "bars", "widget-defaults", O::Shell, 0, 80, "px")
                  .showWhen("bar.capsule"),
              colorPicker("bar.capsule_fill", "bars", "widget-defaults", O::Shell, "surface_container")
                  .showWhen("bar.capsule"),
              colorPicker("bar.capsule_foreground", "bars", "widget-defaults", O::Shell, "on_surface")
                  .showWhen("bar.capsule"),
              colorPicker("bar.capsule_border", "bars", "widget-defaults", O::Shell, "").showWhen("bar.capsule"),
              range("bar.capsule_border_width", "bars", "widget-defaults", O::Shell, 10, 0, 80, 5, " × 0.1 px")
                  .showWhen("bar.capsule"),
              range("bar.capsule_padding", "bars", "widget-defaults", O::Shell, 6, 0, 48, 1, " px")
                  .showWhen("bar.capsule"),
              range("bar.capsule_opacity", "bars", "widget-defaults", O::Shell, 100, 0, 100, 1, "%")
                  .showWhen("bar.capsule"),
              list("bar.start", "bars", "widget-sections", O::Shell, {"launcher", "wallpaper", "workspaces"}),
              list("bar.center", "bars", "widget-sections", O::Shell, {"clock"}),
              list(
                  "bar.end", "bars", "widget-sections", O::Shell,
                  {"media", "tray", "notifications", "clipboard", "network", "bluetooth", "volume", "brightness",
                   "battery", "control-center", "session"}
              ),
          }
      ));
      result.append_range(inStorage(
          Storage::Dock,
          {
              toggle("dock.enabled", "dock", "behavior", O::Shell, false),
              toggle("dock.active_monitor_only", "dock", "behavior", O::Shell, false),
              segmented("dock.auto_hide_mode", "dock", "behavior", O::Shell, {"Off", "On", "Smart"}, 0)
                  .showWhen("dock.enabled"),
              stepper("dock.auto_hide_reveal_delay_ms", "dock", "behavior", O::Shell, 250, 0, 2000, 50, "ms")
                  .showUnless("dock.auto_hide_mode", std::string("Off")),
              toggle("dock.reserve_space", "dock", "behavior", O::Shell, true),
              segmented("dock.layer", "dock", "behavior", O::Shell, {"Top", "Overlay"}, 0),
              toggle("dock.show_running", "dock", "behavior", O::Shell, true),
              toggle("dock.show_dots", "dock", "behavior", O::Shell, false),
              toggle("dock.show_instance_count", "dock", "behavior", O::Shell, true),
              segmented("dock.position", "dock", "layout-spacing", O::Shell, {"Top", "Bottom", "Left", "Right"}, 1)
                  .showWhen("dock.enabled"),
              range("dock.icon_size", "dock", "layout-spacing", O::Shell, 48, 16, 128, 1, " px")
                  .showWhen("dock.enabled"),
              range("dock.main_axis_padding", "dock", "layout-spacing", O::Shell, 16, 0, 100, 1, " px"),
              range("dock.cross_axis_padding", "dock", "layout-spacing", O::Shell, 8, 0, 100, 1, " px"),
              range("dock.item_spacing", "dock", "layout-spacing", O::Shell, 6, 0, 100, 1, " px"),
              range("dock.margin_ends", "dock", "layout-spacing", O::Shell, 0, 0, 500, 1, " px"),
              range("dock.margin_edge", "dock", "layout-spacing", O::Shell, 0, 0, 100, 1, " px"),
              segmented("dock.launcher_position", "dock", "launcher", O::Shell, {"None", "Start", "End"}, 0),
              entry("dock.launcher_icon", "dock", "launcher", O::Shell, "grid-dots")
                  .showUnless("dock.launcher_position", std::string("None")),
              entry("dock.launcher_custom_image", "dock", "launcher", O::Shell, "")
                  .showUnless("dock.launcher_position", std::string("None"))
                  .withPath(PathKind::Image),
              toggle("dock.launcher_custom_image_colorize", "dock", "launcher", O::Shell, false)
                  .showUnless("dock.launcher_position", std::string("None")),
              range("dock.radius", "dock", "shape", O::Shell, 16, 0, 80, 1, " px"),
              range("dock.radius_top_left", "dock", "shape", O::Shell, 16, 0, 80, 1, " px"),
              range("dock.radius_top_right", "dock", "shape", O::Shell, 16, 0, 80, 1, " px"),
              range("dock.radius_bottom_left", "dock", "shape", O::Shell, 16, 0, 80, 1, " px"),
              range("dock.radius_bottom_right", "dock", "shape", O::Shell, 16, 0, 80, 1, " px"),
              toggle("dock.concave_edge_corners", "dock", "shape", O::Shell, true),
              colorPicker("dock.border", "dock", "shape", O::Shell, "outline_variant"),
              range("dock.border_width", "dock", "shape", O::Shell, 0, 0, 200, 5, " × 0.1 px"),
              range("dock.background_opacity", "dock", "effects", O::Shell, 88, 0, 100, 1, "%"),
              toggle("dock.compositor_blur", "dock", "effects", O::Shell, true),
              toggle("dock.shadow", "dock", "effects", O::Shell, true),
              toggle("dock.icon_shadow", "dock", "effects", O::Shell, false),
              toggle("dock.colorize_icons", "dock", "effects", O::Shell, false),
              range("dock.icon_saturation", "dock", "effects", O::Shell, 100, 0, 100, 1, "%"),
              toggle("dock.magnification", "dock", "icon-focus-styling", O::Shell, true).showWhen("dock.enabled"),
              range("dock.magnification_scale", "dock", "icon-focus-styling", O::Shell, 145, 100, 200, 5, "%")
                  .showWhen("dock.magnification"),
              range("dock.active_scale", "dock", "icon-focus-styling", O::Shell, 100, 10, 175, 5, "%"),
              range("dock.inactive_scale", "dock", "icon-focus-styling", O::Shell, 85, 10, 100, 5, "%"),
              range("dock.active_opacity", "dock", "icon-focus-styling", O::Shell, 100, 0, 100, 1, "%"),
              range("dock.inactive_opacity", "dock", "icon-focus-styling", O::Shell, 85, 0, 100, 1, "%"),
              list("dock.pinned", "dock", "pinned-applications", O::Shell, {}).labels(ChoiceSource::Applications),
          }
      ));
      result.append_range(
          std::vector<Setting>{

              toggle(
                  "desktop_widgets.enabled", "desktop-widgets", "desktop-widgets", O::Shell, true,
                  "edit widgets widget editor"
              )
                  .editsWidgets("settings.controls.desktop-widgets-unavailable")
                  .effect(Effect::Rebuild),
              segmented("shell.launcher.layout", "launcher", "launcher", O::Shell, {"Full", "Simple"}),
              choice(
                  "shell.launcher.default_view", "launcher", "launcher", O::Shell,
                  {"Recent", "Pinned", "All", "Categories"}
              ),
              toggle("shell.launcher.categories", "launcher", "launcher", O::Shell, true),
              choice(
                  "shell.window_switcher.style", "overview", "window-switcher", O::Shell,
                  {"Carousel", "Compact", "Grid", "Icons"}
              ),
              toggle("shell.window_switcher.mru", "overview", "window-switcher", O::Shell, false),
              segmented(
                  "shell.panel.transparency_mode", "panels", "appearance", O::Shell, {"Solid", "Soft", "Glass"}, 0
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
              toggle("lockscreen_widgets.enabled", "login", "widgets", O::Shell, false, "edit widgets widget editor")
                  .effect(Effect::Rebuild)
                  .editsWidgets("settings.controls.lock-widgets-unavailable")
                  .showWhen("lockscreen.enabled"),

              choice(
                  "layout.mode", "layout", "default-layout", O::Compositor,
                  {"Stacking", "Scrolling", "Dwindle", "Master"}, 0, "tiling tiled floating split layout arrangement"
              )
                  .effect(Effect::Rebuild)
                  .unlisted(),
              range("layout.gap", "layout", "spacing", O::Compositor, 8, 0, 40, 2, " px").readRange(0, 500),
              range("appearance.corner_radius", "layout", "spacing", O::Compositor, 10, 0, 100, 2, " px"),
              choice("appearance.corner_shape", "layout", "spacing", O::Compositor, {"Smooth", "Circular"}),
              toggle("input.tiled_edge_resize", "layout", "interaction", O::Compositor, false),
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
              toggle("layout.scrolling.center_on_overview_select", "overview", "navigation", O::Compositor, false),
              toggle("workspaces.back_and_forth", "workspaces", "switching", O::Compositor, false),
              toggle("workspaces.empty_above", "workspaces", "workspace-model", O::Compositor, false),
              choice(
                  "output.layout.mode", "workspaces", "per-monitor-setup", O::Compositor,
                  {"Inherit default", "Stacking", "Scrolling", "Dwindle", "Master"}
              )
                  .storeIn(Storage::Output),

              toggle("shell.animation.enabled", "effects", "desktop-motion", O::Shell, true).effect(Effect::Motion),
              toggle("animation.enabled", "effects", "desktop-motion", O::Compositor, true).effect(Effect::Motion),
              range("shell.animation.speed", "effects", "desktop-motion", O::Shell, 100, 50, 200, 10, "%"),
              toggle("appearance.blur.client_requests", "effects", "visual-effects", O::Compositor, true),
              range("appearance.blur.radius", "effects", "visual-effects", O::Compositor, 5, 0, 12, 1, " px")
                  .readRange(0, 100),
              entry("effects.border", "effects", "visual-effects", O::Compositor, ""),
              entry("effects.cursor", "effects", "visual-effects", O::Compositor, ""),
              toggle("effects.border_unfocused", "effects", "visual-effects", O::Compositor, false),

              choice(
                  "input.keyboard.layout", "keyboard", "layout", O::Compositor,
                  {"English (US)", "German", "French", "English (UK)"}
              )
                  .emptyAbsent()
                  .custom(),
              toggle("input.keyboard.numlock_toggle", "keyboard", "layout", O::Compositor, false),
              stepper("input.keyboard.repeat_delay", "keyboard", "key-repeat", O::Compositor, 600, 100, 1000, 50, " ms")
                  .readRange(0, 10000),
              stepper("input.keyboard.repeat_rate", "keyboard", "key-repeat", O::Compositor, 25, 5, 60, 5, "/s")
                  .readRange(0, 1000),
              entry("input.keyboard.options", "keyboard", "layout", O::Compositor, ""),

              range("input.mouse.sensitivity", "pointer", "mouse", O::Compositor, 0, -100, 100, 10, "%"),
              choice("input.mouse.accel_profile", "pointer", "mouse", O::Compositor, {"Adaptive", "Flat"}),
              toggle("input.mouse.natural_scroll", "pointer", "mouse", O::Compositor, false),
              toggle("input.mouse.left_handed", "pointer", "mouse", O::Compositor, false),
              toggle("input.touchpad.tap", "touchpad", "touchpad", O::Compositor, true)
                  .showWhen("input.touchpad.enabled"),
              toggle("input.touchpad.natural_scroll", "touchpad", "touchpad", O::Compositor, true)
                  .showWhen("input.touchpad.enabled"),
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
              choice("general.xwayland_primary_output", "startup", "compatibility", O::Compositor, outputChoices)
                  .labels(ChoiceSource::Outputs),

              chordList("keybinds.cancel", "navigation-keys", "panel-navigation", O::Shell, {"Escape"}),
              chordList("keybinds.category_next", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+Tab"}),
              chordList(
                  "keybinds.category_previous", "navigation-keys", "panel-navigation", O::Shell,
                  {"Ctrl+Shift+ISO_Left_Tab"}
              ),
              chordList("keybinds.copy", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+c"}),
              chordList("keybinds.delete", "navigation-keys", "panel-navigation", O::Shell, {"Delete"}),
              chordList("keybinds.down", "navigation-keys", "panel-navigation", O::Shell, {"Down"}),
              chordList("keybinds.left", "navigation-keys", "panel-navigation", O::Shell, {"Left"}),
              chordList("keybinds.right", "navigation-keys", "panel-navigation", O::Shell, {"Right"}),
              chordList("keybinds.save", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+s"}),
              chordList("keybinds.select_all", "navigation-keys", "panel-navigation", O::Shell, {"Ctrl+a"}),
              chordList("keybinds.tab_next", "navigation-keys", "panel-navigation", O::Shell, {"Tab"}),
              chordList(
                  "keybinds.tab_previous", "navigation-keys", "panel-navigation", O::Shell, {"Shift+ISO_Left_Tab"}
              ),
              chordList("keybinds.up", "navigation-keys", "panel-navigation", O::Shell, {"Up"}),
              chordList(
                  "keybinds.validate", "navigation-keys", "panel-navigation", O::Shell, {"Return", "KP_Enter", "space"}
              ),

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
              choice("output.sdr_gamut", "displays", "display-features", O::Compositor, {"Native", "sRGB"}, 0)
                  .showWhen("output.enabled")
                  .storeIn(Storage::Output),

              toggle("nightlight.enabled", "nightlight", "night-light", O::Shell, false),
              range("nightlight.temperature_night", "nightlight", "night-light", O::Shell, 4000, 2500, 6500, 100, " K")
                  .showWhen("nightlight.enabled"),
              range("nightlight.temperature_day", "nightlight", "night-light", O::Shell, 6500, 4000, 7500, 100, " K")
                  .showWhen("nightlight.enabled"),
              toggle("nightlight.force", "nightlight", "night-light", O::Shell, false).showWhen("nightlight.enabled"),
              // TODO: fake data. Constant brightness; read and set it through the brightness service.
              range("brightness.level", "nightlight", "brightness", O::Service, 80, 10, 100, 5, "%"),
              toggle("brightness.enable_ddcutil", "nightlight", "brightness", O::Shell, false),

              // TODO: fake data. Invented audio devices and volumes; list real sinks and sources.
              choice("sound.output", "sound", "playback", O::Service, {"Built-in speakers", "USB audio", "Headphones"}),
              range("sound.volume", "sound", "playback", O::Service, 60, 0, 100, 1, "%"),
              choice("sound.input", "sound", "recording", O::Service, {"Built-in microphone", "USB microphone"}),
              range("sound.input_volume", "sound", "recording", O::Service, 70, 0, 100, 1, "%"),
              toggle("audio.enable_sounds", "sound", "desktop-sounds", O::Shell, true),
              range("audio.sound_volume", "sound", "desktop-sounds", O::Shell, 50, 0, 100, 5, "%")
                  .showWhen("audio.enable_sounds"),
              toggle("audio.enable_overdrive", "sound", "playback", O::Shell, false),

              // TODO: fake data. Invented Wi-Fi state and networks; read them from the network service.
              toggle("network.wifi", "network", "wi-fi", O::Service, true),
              choice("network.active", "network", "wi-fi", O::Service, {"Home", "Studio", "Guest"})
                  .showWhen("network.wifi"),
              // TODO: fake data. Constant Bluetooth state; read it from the Bluetooth service.
              toggle("bluetooth.enabled", "bluetooth", "general", O::Service, true),
              toggle("bluetooth.connect_when_enabled", "bluetooth", "general", O::Shell, false),
              toggle("bluetooth.connection_notifications", "bluetooth", "general", O::Shell, false),

              // TODO: fake data. Constant power profile; read it from the power profiles service.
              choice("power.profile", "power", "power-profile", O::Service, {"Balanced", "Power saver", "Performance"}),
              toggle("idle.behavior.lock.enabled", "power", "when-idle", O::Shell, false),
              stepper("idle.behavior.lock.timeout", "power", "when-idle", O::Shell, 10, 1, 60, 1, " min")
                  .showWhen("idle.behavior.lock.enabled"),
              toggle("idle.behavior.screen-off.enabled", "power", "when-idle", O::Shell, false),
              stepper("idle.behavior.screen-off.timeout", "power", "when-idle", O::Shell, 11, 1, 60, 1, " min")
                  .showWhen("idle.behavior.screen-off.enabled"),
              toggle("lockscreen.lock_before_suspend", "power", "suspend", O::Shell, true),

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
              toggle("shell.telemetry_enabled", "privacy", "desktop-privacy", O::Shell, false),
              toggle("shell.offline_mode", "privacy", "desktop-privacy", O::Shell, false),
              toggle("screencast.disable_dynamic_confirmation", "privacy", "screen-sharing", O::Compositor, false),
              toggle("input.x11_input_allow", "privacy", "application-permissions", O::Compositor, false),

              range("accessibility.ui_scale", "accessibility", "readability", O::Shell, 100, 75, 175, 5, "%"),
              toggle("accessibility.high_contrast", "accessibility", "readability", O::Shell, false),
              toggle("accessibility.reduce_motion", "accessibility", "motion", O::Shell, false)
                  .writesCompositor()
                  .effect(Effect::Motion),
              toggle("shell.readline_shortcuts", "accessibility", "interaction", O::Shell, false),

              choice("shell.lang", "general", "language-region", O::Shell, {"", "en"})
                  .labels(ChoiceSource::Languages)
                  .effect(Effect::Language),
              entry("shell.time_format", "general", "date-time", O::Shell, "{:%H:%M}"),
              toggle("control_center.calendar.show_week_numbers", "general", "date-time", O::Shell, false),
              segmented("weather.unit", "general", "units", O::Shell, {"Celsius", "Fahrenheit"}),
              entry("animation.border.effect", "animations", "window-borders", O::Compositor, ""),
              toggle("animation.border.enabled", "animations", "window-borders", O::Compositor, true).headerToggle(),
              range("animation.dialogs.dim", "animations", "dialogs", O::Compositor, 30, 0, 100, 1, "%"),
              stepper("animation.dialogs.duration_ms", "animations", "dialogs", O::Compositor, 250, 1, 10000, 1, "ms"),
              toggle("animation.dialogs.enabled", "animations", "dialogs", O::Compositor, true).headerToggle(),
              range("animation.dim_unfocused.dim", "animations", "inactive-windows", O::Compositor, 0, 0, 100, 1, "%"),
              stepper(
                  "animation.dim_unfocused.duration_ms", "animations", "inactive-windows", O::Compositor, 250, 1, 10000,
                  1, "ms"
              ),
              entry("animation.dim_unfocused.effect", "animations", "inactive-windows", O::Compositor, ""),
              toggle("animation.dim_unfocused.enabled", "animations", "inactive-windows", O::Compositor, true)
                  .headerToggle(),
              stepper("animation.duration_ms", "effects", "desktop-motion", O::Compositor, 250, 1, 10000, 1, "ms"),
              stepper("animation.layers.duration_ms", "animations", "panels", O::Compositor, 250, 1, 10000, 1, "ms"),
              entry("animation.layers.effect", "animations", "panels", O::Compositor, ""),
              toggle("animation.layers.enabled", "animations", "panels", O::Compositor, false).headerToggle(),
              entry("animation.overview.effect", "animations", "overview", O::Compositor, ""),
              toggle("animation.overview.enabled", "animations", "overview", O::Compositor, true).headerToggle(),
              toggle("animation.scratchpad.blur", "animations", "scratchpads", O::Compositor, false),
              range("animation.scratchpad.dim", "animations", "scratchpads", O::Compositor, 80, 0, 100, 1, "%"),
              entry("animation.scratchpad.effect", "animations", "scratchpads", O::Compositor, ""),
              toggle("animation.scratchpad.enabled", "animations", "scratchpads", O::Compositor, true).headerToggle(),
              range(
                  "animation.windows_drag.coupling", "animations", "window-drag-physics", O::Compositor, 10000, 0,
                  1000000, 1, " × 0.01"
              ),
              range(
                  "animation.windows_drag.damping", "animations", "window-drag-physics", O::Compositor, 650, 100, 10000,
                  1, " × 0.01"
              ),
              range(
                  "animation.windows_drag.max_displacement_px", "animations", "window-drag-physics", O::Compositor,
                  20000, 100, 400000, 1, " × 0.01 px"
              ),
              toggle("animation.windows_drag.physics", "animations", "window-drag-physics", O::Compositor, false)
                  .headerToggle(),
              range(
                  "animation.windows_drag.pointer_response", "animations", "window-drag-physics", O::Compositor, 200, 0,
                  1000, 1, " × 0.01"
              ),
              stepper(
                  "animation.windows_drag.settle_after_pause_s", "animations", "window-drag-physics", O::Compositor,
                  250, 100, 5000, 10, "ms"
              )
                  .scale(1000),
              range(
                  "animation.windows_drag.stiffness", "animations", "window-drag-physics", O::Compositor, 3600, 100,
                  1000000, 1, " × 0.01"
              ),
              entry("animation.windows_in.effect", "animations", "opening-windows", O::Compositor, ""),
              toggle("animation.windows_in.enabled", "animations", "opening-windows", O::Compositor, true)
                  .headerToggle(),
              range("animation.windows_in.scale", "animations", "opening-windows", O::Compositor, 50, 10, 100, 1, "%"),
              choice(
                  "animation.windows_in.style", "animations", "opening-windows", O::Compositor,
                  {"Popin", "Zoom", "Slide", "Fade", "None"}, 0
              ),
              toggle("animation.windows_minimize.enabled", "animations", "minimizing-windows", O::Compositor, true)
                  .headerToggle(),
              range(
                  "animation.windows_minimize.scale", "animations", "minimizing-windows", O::Compositor, 50, 10, 100, 1,
                  "%"
              ),
              entry("animation.windows_move.effect", "animations", "moving-windows", O::Compositor, ""),
              toggle("animation.windows_move.enabled", "animations", "moving-windows", O::Compositor, true)
                  .headerToggle(),
              toggle("animation.windows_opacity.enabled", "animations", "opacity-changes", O::Compositor, true)
                  .headerToggle(),
              entry("animation.windows_out.effect", "animations", "closing-windows", O::Compositor, ""),
              toggle("animation.windows_out.enabled", "animations", "closing-windows", O::Compositor, true)
                  .headerToggle(),
              range("animation.windows_out.scale", "animations", "closing-windows", O::Compositor, 80, 10, 100, 1, "%"),
              choice(
                  "animation.windows_out.style", "animations", "closing-windows", O::Compositor,
                  {"Fade", "Slide", "Popin", "Zoom"}, 2
              ),
              toggle("animation.windows_resize.enabled", "animations", "resizing-windows", O::Compositor, true)
                  .headerToggle(),
              entry("animation.workspaces.effect", "animations", "switching-workspaces", O::Compositor, ""),
              toggle("animation.workspaces.enabled", "animations", "switching-workspaces", O::Compositor, true)
                  .headerToggle(),
              choice(
                  "animation.workspaces.style", "animations", "switching-workspaces", O::Compositor,
                  {"Slide", "Reveal"}, 0
              )
                  .allowChoiceWhen("Reveal", Condition::notEqual("animation.workspaces.effect", std::string{})),
              range("appearance.blur.brightness", "effects", "blur", O::Compositor, 90, 0, 200, 1, "%"),
              range("appearance.blur.contrast", "effects", "blur", O::Compositor, 90, 0, 200, 1, "%"),
              toggle("appearance.blur.enabled", "effects", "blur", O::Compositor, true),
              range("appearance.blur.noise", "effects", "blur", O::Compositor, 2, 0, 100, 1, "%"),
              toggle("appearance.blur.optimized", "effects", "blur", O::Compositor, true),
              stepper("appearance.blur.passes", "effects", "blur", O::Compositor, 2, 0, 8, 1),
              range("appearance.blur.saturation", "effects", "blur", O::Compositor, 110, 0, 200, 1, "%"),
              range("appearance.border_width", "decorations", "window-frame", O::Compositor, 2, 0, 100, 1, " px"),
              range("appearance.drag_opacity", "decorations", "window-frame", O::Compositor, 75, 0, 100, 1, "%"),
              toggle("appearance.opaque_fullscreen", "decorations", "window-frame", O::Compositor, true),
              range("appearance.outer_border_width", "decorations", "window-frame", O::Compositor, 0, 0, 100, 1, " px"),
              toggle("appearance.prefer_no_csd", "decorations", "window-frame", O::Compositor, true),
              toggle("appearance.shadow.enabled", "effects", "shadow", O::Compositor, true),
              range("appearance.shadow.offset_x", "effects", "shadow", O::Compositor, 2, -200, 200, 1, " px"),
              range("appearance.shadow.offset_y", "effects", "shadow", O::Compositor, 2, -200, 200, 1, " px"),
              range("appearance.shadow.softness", "effects", "shadow", O::Compositor, 10, 0, 200, 1, " px"),
              choice(
                  "appearance.tab_bar.attach", "decorations", "tab-bar", O::Compositor, {"None", "Joined", "Framed"}, 0
              ),
              optionalStepper(
                  "appearance.tab_bar.corner_radius", "decorations", "tab-bar", O::Compositor, 0, 100, "px"
              ),
              entry("appearance.tab_bar.font", "decorations", "tab-bar", O::Compositor, "sans 10"),
              optionalStepper("appearance.tab_bar.gap", "decorations", "tab-bar", O::Compositor, 0, 500, "px"),
              range("appearance.tab_bar.height", "decorations", "tab-bar", O::Compositor, 24, 2, 400, 1, " px"),
              toggle("appearance.tab_bar.hide_when_single", "decorations", "tab-bar", O::Compositor, false),
              stepper("appearance.tab_bar.max_tabs", "decorations", "tab-bar", O::Compositor, 0, 0, 64, 1),
              choice("appearance.tab_bar.overflow", "decorations", "tab-bar", O::Compositor, {"Scroll", "Shrink"}, 0),
              range("appearance.tab_bar.padding", "decorations", "tab-bar", O::Compositor, 8, 0, 64, 1, " px"),
              choice(
                  "appearance.tab_bar.position", "decorations", "tab-bar", O::Compositor,
                  {"Top", "Bottom", "Left", "Right"}, 0
              ),
              range("appearance.tab_bar.tab_gap", "decorations", "tab-bar", O::Compositor, 2, 0, 64, 1, " px"),
              choice(
                  "appearance.tab_bar.title_align", "decorations", "tab-bar", O::Compositor,
                  {"Left", "Center", "Right"}, 1
              ),
              entry("appearance.tab_bar.title_format", "decorations", "tab-bar", O::Compositor, "{title}"),
              toggle("appearance.tab_bar.visible", "decorations", "tab-bar", O::Compositor, true),
              toggle("appearance.title_bar.button_background", "decorations", "title-bar", O::Compositor, true),
              optionalStepper(
                  "appearance.title_bar.button_corner_radius", "decorations", "title-bar", O::Compositor, 0, 100, "px"
              ),
              range("appearance.title_bar.button_gap", "decorations", "title-bar", O::Compositor, 8, 0, 100, 1, " px"),
              choice(
                  "appearance.title_bar.button_glyph", "decorations", "title-bar", O::Compositor,
                  {"Always", "Hover", "Never"}, 1
              ),
              optionalStepper(
                  "appearance.title_bar.button_glyph_size", "decorations", "title-bar", O::Compositor, 1, 128, "px"
              ),
              range(
                  "appearance.title_bar.button_glyph_stroke", "decorations", "title-bar", O::Compositor, -100, -100,
                  1600, 1, " × 0.01 px"
              ),
              optionalStepper(
                  "appearance.title_bar.button_padding", "decorations", "title-bar", O::Compositor, 0, 100, "px"
              ),
              optionalStepper(
                  "appearance.title_bar.button_size", "decorations", "title-bar", O::Compositor, 1, 128, "px"
              )
                  .capAt("appearance.title_bar.height"),
              entry("appearance.title_bar.font", "decorations", "title-bar", O::Compositor, "sans 10"),
              range("appearance.title_bar.height", "decorations", "title-bar", O::Compositor, 28, 16, 128, 1, " px"),
              choice(
                  "appearance.title_bar.title_align", "decorations", "title-bar", O::Compositor,
                  {"Left", "Center", "Right"}, 0
              ),
              colorPicker("colors.accent_primary", "appearance", "window-colors", O::Compositor, "#7aa3ffff"),
              colorPicker("colors.accent_secondary", "appearance", "window-colors", O::Compositor, "#f5c96bff"),
              colorPicker("colors.backdrop", "appearance", "window-colors", O::Compositor, "#000000ff"),
              colorPicker("colors.background", "appearance", "window-colors", O::Compositor, "#141419ff"),
              colorPicker("colors.border.focused", "decorations", "border-colors", O::Compositor, "#7aa3ffff"),
              colorPicker("colors.border.outer", "decorations", "border-colors", O::Compositor, "#1a1a1fff"),
              colorPicker("colors.border.unfocused", "decorations", "border-colors", O::Compositor, "#292933ff"),
              colorPicker("colors.error", "appearance", "window-colors", O::Compositor, "#ff6b6bff"),
              colorPicker("colors.insert_hint", "appearance", "window-colors", O::Compositor, "#7fc8ff80"),
              colorPicker(
                  "colors.overview.background_tint", "decorations", "workspace-overview-colors", O::Compositor,
                  "#10101430"
              ),
              colorPicker(
                  "colors.overview.badge", "decorations", "workspace-overview-colors", O::Compositor, "#7aa3ffff"
              ),
              colorPicker(
                  "colors.overview.workspace_background", "decorations", "workspace-overview-colors", O::Compositor,
                  "#00000044"
              ),
              colorPicker("colors.shadow", "appearance", "window-colors", O::Compositor, "#0000007f"),
              colorPicker("colors.tab_bar.active", "decorations", "tab-bar-colors", O::Compositor, "#7aa3ffff"),
              colorPicker("colors.tab_bar.active_text", "decorations", "tab-bar-colors", O::Compositor, "#141419ff"),
              colorPicker(
                  "colors.tab_bar.active_unfocused", "decorations", "tab-bar-colors", O::Compositor, "#292933ff"
              ),
              colorPicker(
                  "colors.tab_bar.active_unfocused_text", "decorations", "tab-bar-colors", O::Compositor, "#e8e8eaff"
              ),
              colorPicker("colors.tab_bar.background", "decorations", "tab-bar-colors", O::Compositor, "#1a1a1fff"),
              colorPicker("colors.tab_bar.tab_gap", "decorations", "tab-bar-colors", O::Compositor, "#0d0d10ff"),
              colorPicker("colors.tab_bar.text", "decorations", "tab-bar-colors", O::Compositor, "#8a8a92ff"),
              colorPicker("colors.tab_bar.urgent", "decorations", "tab-bar-colors", O::Compositor, "#ff6b6bff"),
              colorPicker("colors.tab_bar.urgent_text", "decorations", "tab-bar-colors", O::Compositor, "#141419ff"),
              colorPicker("colors.text_muted", "appearance", "window-colors", O::Compositor, "#8a8a92ff"),
              colorPicker("colors.text_primary", "appearance", "window-colors", O::Compositor, "#e8e8eaff"),
              colorPicker("colors.title_bar.background", "decorations", "title-bar-colors", O::Compositor, "#292933ff"),
              colorPicker(
                  "colors.title_bar.background_unfocused", "decorations", "title-bar-colors", O::Compositor, "#1a1a1fff"
              ),
              colorPicker("colors.title_bar.close", "decorations", "title-bar-colors", O::Compositor, "#ff6b6bff"),
              colorPicker(
                  "colors.title_bar.close_glyph", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker(
                  "colors.title_bar.close_glyph_hover", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker("colors.title_bar.maximize", "decorations", "title-bar-colors", O::Compositor, "#7aa3ffff"),
              colorPicker(
                  "colors.title_bar.maximize_glyph", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker(
                  "colors.title_bar.maximize_glyph_hover", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker("colors.title_bar.minimize", "decorations", "title-bar-colors", O::Compositor, "#ffd166ff"),
              colorPicker(
                  "colors.title_bar.minimize_glyph", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker(
                  "colors.title_bar.minimize_glyph_hover", "decorations", "title-bar-colors", O::Compositor, "#141419ff"
              ),
              colorPicker("colors.title_bar.text", "decorations", "title-bar-colors", O::Compositor, "#e8e8eaff"),
              colorPicker(
                  "colors.title_bar.text_unfocused", "decorations", "title-bar-colors", O::Compositor, "#8a8a92ff"
              ),
              colorPicker("colors.warning", "appearance", "window-colors", O::Compositor, "#f5c96bff"),
              toggle("effects.in_capture", "effects", "shader-effects", O::Compositor, false),
              stepper("effects.max_fps", "effects", "shader-effects", O::Compositor, 0, 0, 240, 1, "fps"),
              entry("effects.screen", "effects", "shader-effects", O::Compositor, ""),
              entry("effects.screen_cast", "effects", "shader-effects", O::Compositor, ""),
              entry("effects.window", "effects", "shader-effects", O::Compositor, ""),
              toggle("general.attach_modal_dialogs", "layout", "window-behavior", O::Compositor, true),
              toggle("general.focus_on_activate", "layout", "window-behavior", O::Compositor, false),
              toggle("general.honor_restored_maximize", "layout", "window-behavior", O::Compositor, false),
              toggle("general.nvidia_sync_workaround", "startup", "compatibility", O::Compositor, true),
              toggle("general.show_cheatsheet", "startup", "compatibility", O::Compositor, true),
              toggle("general.xwayland", "startup", "compatibility", O::Compositor, true),
              toggle("general.xwayland_native_resolution", "startup", "compatibility", O::Compositor, false),
              toggle("general.xwayland_xsettings", "startup", "compatibility", O::Compositor, true),
              toggle("input.client_window_drag", "pointer", "input-behavior", O::Compositor, true),
              toggle("input.cursor.follows_focus", "pointer", "cursor", O::Compositor, false),
              toggle("input.cursor.hardware_cursor", "pointer", "cursor", O::Compositor, true),
              toggle("input.cursor.hide_on_touch", "pointer", "cursor", O::Compositor, true),
              stepper("input.cursor.hide_timeout_ms", "pointer", "cursor", O::Compositor, 0, 0, 3600000, 1, "ms"),
              toggle("input.cursor.hide_when_typing", "pointer", "cursor", O::Compositor, false),
              range("input.cursor.size", "pointer", "cursor", O::Compositor, 24, 1, 512, 1, " px"),
              entry("input.cursor.theme", "pointer", "cursor", O::Compositor, ""),
              toggle("input.cursor.warp_on_open", "pointer", "cursor", O::Compositor, false),
              stepper(
                  "input.drag_edge_scroll.delay_ms", "pointer", "drag-edge-scroll", O::Compositor, 100, 0, 10000, 1,
                  "ms"
              ),
              toggle("input.drag_edge_scroll.enabled", "pointer", "drag-edge-scroll", O::Compositor, true),
              range(
                  "input.drag_edge_scroll.trigger_zone", "pointer", "drag-edge-scroll", O::Compositor, 30, 1, 1000, 1,
                  " px"
              ),
              toggle("input.focus.refocus_raises", "pointer", "focus", O::Compositor, true),
              entry("input.keyboard.model", "keyboard", "keyboard-details", O::Compositor, ""),
              choice(
                  "input.keyboard.track_layout", "keyboard", "keyboard-details", O::Compositor, {"Global", "Window"}, 0
              ),
              entry("input.keyboard.variant", "keyboard", "keyboard-details", O::Compositor, ""),
              toggle("input.middle_click_paste", "pointer", "input-behavior", O::Compositor, true),
              choice(
                  "input.mod_right_double_click", "pointer", "input-behavior", O::Compositor, {"None", "Maximize"}, 0
              ),
              toggle("input.tablet.enabled", "tablet", "tablet", O::Compositor, true),
              toggle("input.tablet.left_handed", "tablet", "tablet", O::Compositor, false),
              toggle("input.tablet.map_to_focused_output", "tablet", "tablet", O::Compositor, false),
              toggle("input.tablet.map_to_focused_window", "tablet", "tablet", O::Compositor, false),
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
              choice(
                  "input.window_drag_toggle", "pointer", "input-behavior", O::Compositor,
                  {"None", "Floating", "Pinned"}, 0
              ),
              choice("layout.client_maximize", "layout", "layout-behavior", O::Compositor, {"Column", "Edges"}, 0),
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
              toggle("layout.scrolling.center_underfull_strip", "layout", "scrolling-layout", O::Compositor, true)
                  .showWhen("layout.mode", std::string("Scrolling")),
              range("layout.scrolling.scroll_step", "layout", "scrolling-layout", O::Compositor, 60, 1, 1000, 1, " px")
                  .showWhen("layout.mode", std::string("Scrolling")),
              toggle("layout.stacking.drop_zones", "layout", "stacking-layout", O::Compositor, true)
                  .showWhen("layout.mode", std::string("Stacking")),
              stepper("layout.struts.bottom", "layout", "screen-margins", O::Compositor, 0, -65535, 65535, 1, "px"),
              stepper("layout.struts.left", "layout", "screen-margins", O::Compositor, 0, -65535, 65535, 1, "px"),
              stepper("layout.struts.right", "layout", "screen-margins", O::Compositor, 0, -65535, 65535, 1, "px"),
              stepper("layout.struts.top", "layout", "screen-margins", O::Compositor, 0, -65535, 65535, 1, "px"),
              choice(
                  "layout.tabs.default_display", "decorations", "tabbed-windows", O::Compositor, {"Normal", "Tabbed"}, 0
              ),
              toggle("layout.tabs.middle_click_closes", "decorations", "tabbed-windows", O::Compositor, false),
              toggle("layout.tabs.scroll_switches_tabs", "decorations", "tabbed-windows", O::Compositor, true),
              toggle("layout.tabs.wrap_focus", "decorations", "tabbed-windows", O::Compositor, true),
              toggle("overview.background_blur", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.close_buttons", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.right_button_pan", "overview", "workspace-overview", O::Compositor, false),
              range(
                  "overview.scroll_factor_horizontal", "overview", "workspace-overview", O::Compositor, 100, 10, 1000,
                  1, " × 0.01"
              ),
              range(
                  "overview.scroll_factor_vertical", "overview", "workspace-overview", O::Compositor, 100, 10, 1000, 1,
                  " × 0.01"
              ),
              entry("overview.shortcut_keys", "overview", "workspace-overview", O::Compositor, "1234567890"),
              toggle("overview.shortcuts", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.spread.all_outputs", "overview", "window-spread", O::Compositor, true),
              toggle("overview.spread.all_workspaces", "overview", "window-spread", O::Compositor, true),
              toggle("overview.spread.workspace_strip", "overview", "window-spread", O::Compositor, true),
              toggle("overview.titles", "overview", "workspace-overview", O::Compositor, true),
              toggle("overview.workspace_wallpaper", "overview", "workspace-overview", O::Compositor, true),
              range("overview.zoom", "overview", "workspace-overview", O::Compositor, 50, 10, 75, 1, "%"),
              choice(
                  "workspaces.cross_output_switch", "workspaces", "workspace-behavior", O::Compositor,
                  {"Focus", "Pull"}, 0
              ),
              toggle("theme.sync_color_scheme", "appearance", "color-style", O::Shell, true),
              toggle("shell.show_close_buttons", "appearance", "interface", O::Shell, true),
              toggle("shell.button_borders", "appearance", "borders", O::Shell, true),
              toggle("shell.input_borders", "appearance", "borders", O::Shell, true),
              toggle("shell.popup_borders", "appearance", "borders", O::Shell, true),
              toggle("shell.card_borders", "appearance", "borders", O::Shell, true),
              range("shell.shadow.alpha", "appearance", "effects", O::Shell, 55, 0, 100, 1, "%"),
              toggle("shell.popup_shadows", "appearance", "effects", O::Shell, true),
              colorPicker("wallpaper.fill_color", "wallpaper", "wallpaper-details", O::Shell, ""),
              entry("wallpaper.directory", "wallpaper", "wallpaper-details", O::Shell, "")
                  .withPath(PathKind::Directory),
              entry("wallpaper.directory_light", "wallpaper", "wallpaper-details", O::Shell, "")
                  .withPath(PathKind::Directory),
              entry("wallpaper.directory_dark", "wallpaper", "wallpaper-details", O::Shell, "")
                  .withPath(PathKind::Directory),
              toggle("wallpaper.per_monitor_directories", "wallpaper", "wallpaper-details", O::Shell, false),
              range("wallpaper.edge_smoothness", "wallpaper", "wallpaper-details", O::Shell, 30, 0, 100, 1, "%"),
              toggle("wallpaper.transition_on_startup", "wallpaper", "wallpaper-details", O::Shell, false),
              toggle("wallpaper.sync_transitions", "wallpaper", "wallpaper-details", O::Shell, true),
              toggle("wallpaper.automation.recursive", "wallpaper", "wallpaper-details", O::Shell, false),
              toggle("wallpaper.automation.pause_on_fullscreen", "wallpaper", "wallpaper-details", O::Shell, false),
              toggle("theme.templates.enable_community_templates", "appearance", "app-templates", O::Shell, true),
              toggle("shell.umbriel_audio_provider_enabled", "effects", "compositor-integration", O::Shell, false),
              toggle("shell.umbriel_overview_type_to_launch_enabled", "overview", "launcher", O::Shell, false),
              toggle("shell.umbriel_overview_close_on_launch_enabled", "overview", "launcher", O::Shell, false),
              toggle("shell.screen_corners.enabled", "appearance", "screen-corners", O::Shell, false),
              range("shell.screen_corners.size", "appearance", "screen-corners", O::Shell, 32, 1, 100, 1, ""),
              toggle("shell.launcher.category_icons_only", "launcher", "launcher-details", O::Shell, false),
              toggle("shell.launcher.show_navigation_labels", "launcher", "launcher-details", O::Shell, true),
              toggle("shell.launcher.show_settings_button", "launcher", "launcher-details", O::Shell, true),
              toggle("shell.launcher.show_session_button", "launcher", "launcher-details", O::Shell, true),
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
              list("shell.launcher.pinned", "launcher", "launcher-details", O::Shell, {}),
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
              range("brightness.scheduled_day_brightness", "nightlight", "brightness", O::Shell, 100, 0, 100, 1, "%"),
              range("brightness.scheduled_night_brightness", "nightlight", "brightness", O::Shell, 50, 0, 100, 1, "%"),
              toggle("osd.enabled", "notifications", "osd", O::Shell, true),
              segmented("osd.orientation", "notifications", "osd", O::Shell, {"Horizontal", "Vertical"}, 0),
              choice(
                  "osd.position", "notifications", "osd", O::Shell,
                  {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center",
                   "Center Right", "Center Left", "Center"},
                  2
              ),
              choice(
                  "osd.position_vertical", "notifications", "osd", O::Shell,
                  {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center",
                   "Center Right", "Center Left", "Center"},
                  2
              ),
              range("osd.scale", "notifications", "osd", O::Shell, 100, 50, 250, 5, "%"),
              stepper("osd.offset_x", "notifications", "osd", O::Shell, 20, 0, 200, 1, "px"),
              stepper("osd.offset_y", "notifications", "osd", O::Shell, 8, 0, 200, 1, "px"),
              range("osd.background_opacity", "notifications", "osd", O::Shell, 97, 0, 100, 1, "%"),
              toggle("osd.border", "notifications", "osd", O::Shell, true),
              colorPicker("osd.border_color", "notifications", "osd", O::Shell, "outline_variant"),
              range("osd.border_width", "notifications", "osd", O::Shell, 100, 0, 600, 50, " × 0.01 px"),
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
              segmented("notification.layer", "notifications", "toasts", O::Shell, {"Top", "Overlay"}, 1),
              toggle("notification.newest_on_edge", "notifications", "toasts", O::Shell, false),
              range("notification.scale", "notifications", "toasts", O::Shell, 100, 50, 250, 5, "%"),
              stepper("notification.offset_x", "notifications", "toasts", O::Shell, 20, 0, 200, 1, "px"),
              stepper("notification.offset_y", "notifications", "toasts", O::Shell, 8, 0, 200, 1, "px"),
              stepper("notification.max_visible", "notifications", "toasts", O::Shell, 0, 0, 20, 1, ""),
              range("notification.background_opacity", "notifications", "toasts", O::Shell, 97, 0, 100, 1, "%"),
              toggle("notification.border", "notifications", "toasts", O::Shell, true),
              colorPicker("notification.border_color", "notifications", "toasts", O::Shell, "outline_variant"),
              range("notification.border_width", "notifications", "toasts", O::Shell, 100, 0, 600, 50, " × 0.01 px"),
              toggle("notification.follow_focused_output", "notifications", "toasts", O::Shell, false),
              list("notification.monitors", "notifications", "toasts", O::Shell, {}),
              stepper("notification.history_retention_hours", "notifications", "history", O::Shell, 0, 0, 8760, 1, "h"),
              segmented("shell.panel.floating_layer", "panels", "general", O::Shell, {"Top", "Overlay"}, 1),
              toggle("shell.panel.borders", "panels", "effects", O::Shell, true),
              colorPicker("shell.panel.border_color", "panels", "effects", O::Shell, "outline_variant"),
              range("shell.panel.border_width", "panels", "effects", O::Shell, 100, 0, 2000, 50, " × 0.01 px"),
              toggle("shell.panel.shadow", "panels", "effects", O::Shell, true),
              toggle("shell.panel.list_item_background", "panels", "effects", O::Shell, false),
              stepper("shell.panel.floating_offset", "panels", "effects", O::Shell, 8, 0, 100, 1, "px"),
              toggle("shell.panel.wallpaper_show_names", "wallpaper", "wallpaper-picker", O::Shell, true),
              toggle("control_center.show_shortcut_labels", "panels", "home", O::Shell, true),
              toggle("control_center.show_session_button", "panels", "home", O::Shell, true),
              toggle("control_center.show_avatar_border", "panels", "home", O::Shell, true),
              toggle("shell.session.grid", "power", "session-panel", O::Shell, false),
              stepper("shell.session.grid_columns", "power", "session-panel", O::Shell, 3, 1, 5, 1, "")
                  .showWhen("shell.session.grid"),
              toggle("shell.session.show_shortcuts", "power", "session-panel", O::Shell, true),
              stepper("idle.pre_action_fade_seconds", "power", "idle", O::Shell, 2, 0, 30, 1, "s"),
              toggle("shell.external_ip_enabled", "privacy", "network", O::Shell, false),
              toggle("shell.polkit_agent", "privacy", "authentication", O::Shell, false),
              toggle("shell.polkit_colorize_icons", "privacy", "authentication", O::Shell, false),
              entry("shell.privacy.mic_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
              entry("shell.privacy.cam_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
              entry("shell.privacy.screen_filter_regex", "privacy", "privacy-indicators", O::Shell, ""),
              toggle("lockscreen.enabled", "login", "lock-screen-details", O::Shell, true),
              toggle("lockscreen.dnd", "login", "lock-screen-details", O::Shell, false),
              stepper("lockscreen.grace_period_seconds", "login", "lock-screen-details", O::Shell, 0, 0, 60, 1, "s"),
              list("lockscreen.monitors", "login", "lock-screen-details", O::Shell, {}),
              toggle("lockscreen.fingerprint", "login", "lock-screen-details", O::Shell, true),
              toggle("lockscreen.allow_empty_password", "login", "lock-screen-details", O::Shell, false),
              entry("lockscreen.wallpaper", "login", "lock-screen-details", O::Shell, "").withPath(PathKind::Image),
              range("lockscreen.blur_intensity", "login", "lock-screen-details", O::Shell, 50, 0, 100, 1, "%"),
              range("lockscreen.tint_intensity", "login", "lock-screen-details", O::Shell, 30, 0, 100, 1, "%"),
              colorPicker("lockscreen.tint_color", "login", "lock-screen-details", O::Shell, "surface"),
              range(
                  "lockscreen.transition_duration", "login", "lock-screen-details", O::Shell, 1500, 100, 30000, 100,
                  " ms"
              ),
              range("lockscreen.edge_smoothness", "login", "lock-screen-details", O::Shell, 30, 0, 100, 1, "%"),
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
              range("brightness.minimum_brightness", "nightlight", "brightness", O::Shell, 0, 0, 100, 1, "%"),
              toggle("brightness.sync_all_monitors", "nightlight", "brightness", O::Shell, false),
              list("shell.mpris.blacklist", "general", "media", O::Shell, {}),
              entry("shell.avatar_path", "profile", "picture", O::Shell, "")
                  .effect(Effect::Chrome | Effect::Avatar)
                  .withPath(PathKind::Image, "/var/lib/AccountsService/icons"),
              toggle("shell.circular_avatar", "profile", "picture", O::Shell, true)
                  .effect(Effect::Chrome | Effect::Rebuild),
              toggle("shell.settings_window_translucent", "general", "desktop-preferences", O::Shell, false),
              toggle("shell.settings_expand_all_groups", "general", "desktop-preferences", O::Shell, false)
                  .effect(Effect::Rebuild),
              entry("shell.date_format", "general", "desktop-preferences", O::Shell, "%A, %x"),
              entry("shell.launch_apps_custom_command", "general", "desktop-preferences", O::Shell, ""),
              toggle("shell.clipboard_confirm_clear_history", "clipboard", "clipboard", O::Shell, true),
              entry("shell.clipboard_image_action_command", "clipboard", "clipboard", O::Shell, ""),
              toggle("shell.screenshot.freeze_screen", "screenshots", "capture", O::Shell, true),
              toggle("shell.screenshot.confirm_region", "screenshots", "capture-area", O::Shell, false),
              toggle("shell.screenshot.remember_last_region", "screenshots", "capture-area", O::Shell, false),
              toggle("shell.screenshot.show_cursor", "screenshots", "capture", O::Shell, false),
              range(
                  "shell.screenshot.region_border_width", "screenshots", "capture-area", O::Shell, 200, 0, 2000, 50,
                  " × 0.01 px"
              ),
              range("shell.screenshot.region_dim_opacity", "screenshots", "capture-area", O::Shell, 65, 0, 100, 1, "%"),
              toggle("shell.screenshot.show_region_hint", "screenshots", "capture-area", O::Shell, true),
              toggle("shell.screenshot.show_region_dimensions", "screenshots", "capture-area", O::Shell, true),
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
              toggle("shell.window_switcher.show_caption", "overview", "window-switcher", O::Shell, true),
              toggle("shell.window_switcher.show_count", "overview", "window-switcher", O::Shell, true),
              toggle("shell.window_switcher.show_app_icon", "overview", "window-switcher", O::Shell, true),
              toggle("shell.window_switcher.colorize_icons", "overview", "window-switcher", O::Shell, false),
              toggle("shell.window_switcher.show_all_outputs", "overview", "window-switcher", O::Shell, true),
              toggle("shell.window_switcher.current_workspace_only", "overview", "window-switcher", O::Shell, false),
              range("battery.warning_threshold", "general", "battery", O::Shell, 10, 0, 100, 1, ""),
              toggle("shell.screen_time_enabled", "general", "screen-time", O::Shell, false),
              toggle("shell.screen_time_colorize_icons", "general", "screen-time", O::Shell, false),
              toggle("system.monitor.enabled", "monitor", "monitoring", O::Shell, true),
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
      forWidget(
          result, "taskbar",
          {
              toggle("widget.taskbar.show_all_outputs", "widget", "behavior", O::Shell, false),
              toggle("widget.taskbar.colorize_icons", "widget", "appearance", O::Shell, false),
              toggle("widget.taskbar.show_active_indicator", "widget", "behavior", O::Shell, true),
              colorPicker("widget.taskbar.active_indicator_color", "widget", "appearance", O::Shell, "primary"),
              range("widget.taskbar.active_opacity", "widget", "appearance", O::Shell, 100, 10, 100, 1, "%"),
              range("widget.taskbar.inactive_opacity", "widget", "appearance", O::Shell, 100, 10, 100, 1, "%"),
              range("widget.taskbar.icon_scale", "widget", "appearance", O::Shell, 100, 10, 200, 5, "%"),
              toggle("widget.taskbar.prefer_symbolic_icons", "widget", "content", O::Shell, false),
              range("widget.taskbar.item_spacing", "widget", "appearance", O::Shell, 4, 0, 48, 1, ""),
              toggle("widget.taskbar.pinned", "widget", "content", O::Shell, false),
              range("widget.taskbar.pinned_opacity", "widget", "appearance", O::Shell, 50, 0, 100, 1, "%"),
              toggle("widget.taskbar.show_window_title", "widget", "behavior", O::Shell, false),
              range("widget.taskbar.window_title_max_width", "widget", "content", O::Shell, 100, 10, 200, 1, ""),
              range("widget.taskbar.taskbar_max_width", "widget", "content", O::Shell, 8192, 10, 8192, 1, ""),
              toggle("widget.taskbar.show_running", "widget", "behavior", O::Shell, true),
              toggle("widget.taskbar.only_active_workspace", "widget", "content", O::Shell, false),
              toggle("widget.taskbar.group_by_workspace", "widget", "content", O::Shell, false),
              toggle("widget.taskbar.hide_empty_workspaces", "widget", "behavior", O::Shell, false),
              choice(
                  "widget.taskbar.workspace_group_content", "widget", "content", O::Shell, {"Icons", "Count", "Dots"}, 0
              ),
              colorPicker(
                  "widget.taskbar.workspace_group_active_border_color", "widget", "appearance", O::Shell, "primary"
              ),
              colorPicker(
                  "widget.taskbar.workspace_group_inactive_border_color", "widget", "appearance", O::Shell,
                  "outline_variant"
              ),
              toggle("widget.taskbar.group_single_icon_per_app", "widget", "content", O::Shell, false),
              toggle("widget.taskbar.workspace_group_capsule", "widget", "content", O::Shell, true),
              toggle("widget.taskbar.show_workspace_label", "widget", "behavior", O::Shell, true),
              segmented("widget.taskbar.label_source", "widget", "content", O::Shell, {"Name", "ID"}, 0),
              choice(
                  "widget.taskbar.workspace_label_placement", "widget", "content", O::Shell,
                  {"Corner", "Centered", "Inside Pill"}, 0
              ),
              toggle("widget.taskbar.minimal", "widget", "content", O::Shell, false),
              toggle("widget.taskbar.focused_output_only", "widget", "content", O::Shell, false),
              colorPicker("widget.taskbar.focused_color", "widget", "appearance", O::Shell, "primary"),
              colorPicker("widget.taskbar.occupied_color", "widget", "appearance", O::Shell, "secondary"),
              colorPicker("widget.taskbar.empty_color", "widget", "appearance", O::Shell, "secondary"),
              colorPicker("widget.taskbar.urgent_color", "widget", "appearance", O::Shell, "error"),
          }
      );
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
              range("widget.tray.drawer_background_opacity", "widget", "appearance", O::Shell, 100, 0, 100, 1, "%"),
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
            colorPicker("desktop_widget.button.hover_background", "desktop-widget", "content", O::Shell, "hover"),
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
