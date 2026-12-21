#include "catalog/setting_fields.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>

namespace pollen {
  namespace {
    using namespace fields;
    constexpr auto compositor = Owner::Compositor;
    const StringList inherit{"Inherit", "Yes", "No"};
    const StringList layouts{"Inherit", "Stacking", "Scrolling", "Dwindle", "Master"};

    void inputSettings(std::vector<Setting>& out) {
      Section keys{out, compositor, "keyboard", "layout", "general."};
      keys.select("mod_key", {"Automatic", "Super", "Alt", "Ctrl", "Shift"}).raw().effect(Effect::KeybindModifier);
      Section mouse{out, compositor, "pointer", "button-scrolling", "input.mouse."};
      mouse.select("scroll_button", {"Device default", "Left", "Right", "Middle", "Back", "Forward"})
          .token("Left", std::string("MouseLeft"))
          .token("Right", std::string("MouseRight"))
          .token("Middle", std::string("MouseMiddle"))
          .token("Back", std::string("MouseBack"))
          .token("Forward", std::string("MouseForward"));
      mouse.flag("scroll_button_lock");
      const std::vector touchpadOn{Condition::whenTrue("input.touchpad.enabled")};
      Section pad{out, compositor, "touchpad", "touchpad", "input.touchpad.", Storage::Local, false, touchpadOn};
      pad.percent("sensitivity", 0, -100, 100);
      pad.select("accel_profile", {"Device default", "Adaptive", "Flat"});
      pad.flag("disable_on_external_mouse");
      pad.flag("left_handed");
      pad.group = "tapping-dragging";
      pad.select("click_method", {"Device default", "Button areas", "Finger count"});
      pad.select("tap_button_map", {"Device default", "Right button", "Middle button"});
      pad.flag("tap_and_drag", true);
      pad.select("drag_lock", {"Device default", "Off", "Briefly", "Until the next tap"});
      pad.group = "scrolling";
      pad.select("scroll_method", {"Device default", "Two fingers", "Edge", "Off"}).token("Off", std::string("none"));
      for (const std::string page : {"pointer", "touchpad"}) {
        Section scroll{
            out, compositor, page, "scrolling",
            page == "pointer" ? "input.mouse.scroll_factor." : "input.touchpad.scroll_factor."
        };
        if (page == "touchpad") {
          scroll.visibleWhen = touchpadOn;
        }
        scroll.percent("vertical", 100, 10, 1000).scalarParent();
        scroll.percent("horizontal", 100, 10, 1000).scalarParent();
      }
      Section pointer{out, compositor, "pointer", "drag-edge-scroll", "input."};
      pointer.number("drag_edge_scroll.max_speed", 1500, 1, 100000, " px/s").scale(1);
      pointer.group = "focus";
      pointer.optional("focus.follows_mouse_max_scroll", 0, 100).scale(1);
      Section tablet{out, compositor, "tablet", "tablet", "input.tablet."};
      tablet.text("calibration_matrix").shape(WireShape::Numbers6).emptyInherits();
      for (const std::string edge : {"top_left", "top_right", "bottom_left", "bottom_right"}) {
        Section corner{out, compositor, "gestures", i18n::keySegment(edge) + "-corner", "hot_corners." + edge + "."};
        corner.flag("enabled");
        corner.select("action", {"None", "Workspace overview", "Window overview", "Launcher"})
            .custom()
            .token("Workspace overview", std::string("overview-open"))
            .token("Window overview", std::string("overview-open spread"))
            .token("Launcher", std::string("spawn pollen-msg panel-toggle launcher"))
            .inheritLabel("None")
            .showWhen("hot_corners." + edge + ".enabled");
        corner.number("delay_ms", 500, 0, 10000, " ms");
      }
      Section device{out, compositor, "input-devices", "device", "input.device[].", Storage::Entry};
      device.text("name");
      device.select("enabled", inherit);
      device.group = "pointer";
      device.optional("sensitivity", -100, 100).scale(100);
      device.select("accel_profile", {"Inherit", "Adaptive", "Flat"});
      device.select("left_handed", inherit);
      device.select("natural_scroll", inherit);
      device.select("scroll_button", {"Inherit", "Left", "Right", "Middle", "Back", "Forward"}, 0)
          .token("Left", std::string("MouseLeft"))
          .token("Right", std::string("MouseRight"))
          .token("Middle", std::string("MouseMiddle"))
          .token("Back", std::string("MouseBack"))
          .token("Forward", std::string("MouseForward"));
      device.select("scroll_button_lock", inherit, 0);
      device.group = "touchpad";
      device.select("tap", inherit);
      device.select("tap_and_drag", inherit);
      device.select("drag_lock", {"Inherit", "Off", "Briefly", "Until the next tap"});
      device.select("click_method", {"Inherit", "Button areas", "Finger count"});
      device.select("scroll_method", {"Inherit", "Two fingers", "Edge", "Off"}).token("Off", std::string("none"));
      device.select("tap_button_map", {"Inherit", "Right button", "Middle button"});
      device.select("disable_while_typing", inherit);
      device.group = "keyboard";
      device.text("layout");
      device.optional("repeat_delay", 0, 10000);
      device.optional("repeat_rate", 0, 1000);
      device.text("model");
      device.text("variant");
      device.text("options");
    }

    void workspaceSettings(std::vector<Setting>& out) {
      Section stacking{
          out,
          compositor,
          "layout",
          "stacking-layout",
          "layout.stacking.drop_zone_actions.",
          Storage::Local,
          false,
          {Condition::whenTrue("layout.stacking.drop_zones"), Condition::equal("layout.mode", std::string("Stacking"))}
      };
      for (const std::string edge :
           {"top", "right", "bottom", "left", "top_left", "top_right", "bottom_left", "bottom_right"}) {
        stacking.select(edge, {edge.contains('_') ? "Snap to quarter" : "Snap to half", "Maximize", "Do nothing"});
      }
      Section layout{out, compositor, "layout", "window-behavior", "layout."};
      layout.checks("new_exits_fullscreen", {}, {"Tiled", "Floating", "Pinned"}).shape(WireShape::AllOrList);
      layout.items("extent_presets", {"0.333", "0.5", "0.667"}, {}).shape(WireShape::ExtentPresets);
      Section decor{out, compositor, "decorations", "title-bar", "appearance.title_bar."};
      decor.items("buttons", {"Minimize", "Maximize", "Close"}, {"Minimize", "Maximize", "Close"});
      Section output{out, compositor, "workspaces", "per-monitor-setup", "output.", Storage::Output};
      output.optional("layout.scrolling.default_extent_fraction", 10, 400).scale(100);
      Section workspace{out, compositor, "workspace-rules", "workspace", "workspace[].", Storage::Entry};
      workspace.text("name");
      workspace.select("output", outputChoices).labels(ChoiceSource::Outputs);
      workspace.optional("index", 1, 64);
      workspace.select("home_output", outputChoices).labels(ChoiceSource::Outputs);
      workspace.select("persistent", inherit);
      workspace.optional("order", -100000, 100000);
      Section pad{out, compositor, "scratchpads", "scratchpad", "scratchpad[].", Storage::Entry};
      pad.text("name").namesScratchpad();
      pad.text("spawn_when_empty");
      pad.flag("hide_when_empty");
      pad.flag("capture_launches", true);
      pad.flag("sticky");
      pad.flag("modal", true);
      pad.flag("proportional_size", false);
      const auto globalCount = out.size();
      for (const auto* section : {&workspace, &pad}) {
        Section custom{out, compositor, section->page, "window-layout", section->prefix + "layout.", Storage::Entry};
        custom.select("mode", layouts);
        custom.optional("gap", 0, 500);
        custom.select("stacking.drop_zones", inherit);
        custom.optional("master.default_width_fraction", 10, 90).scale(100);
        custom.select("master.position", {"Inherit", "Left", "Center", "Right"}, 0);
        custom.optional("scrolling.default_extent_fraction", 10, 400).scale(100);
        custom.select("dwindle.preserve_split", inherit, 0);

        // Share the global labels, groups and choices. Scrolling step is desktop-wide.
        for (std::size_t i = 0; i < globalCount; ++i) {
          const auto& id = out[i].id;
          if (!id.starts_with("layout.")
              || id == "layout.scrolling.scroll_step"
              || std::ranges::contains(out, section->prefix + id, &Setting::id)) {
            continue;
          }
          auto field = out[i];
          field.id = section->prefix + id;
          field.page = section->page;
          field.storage = Storage::Entry;
          field.inheritsFrom = id;
          field.visibleWhen.clear();
          if (field.control == Control::Toggle || field.control == Control::Choice) {
            if (field.control == Control::Toggle) {
              field.choices = inherit;
            } else {
              field.choices.insert(field.choices.begin(), "Inherit");
            }
            field.control = Control::Choice;
            field.initial = "Inherit";
          } else if (field.control == Control::Stepper) {
            field.control = Control::OptionalStepper;
            field.initial = std::optional<int>{};
          } else if (field.control == Control::List || field.control == Control::MultiSelect) {
            field.initial = StringList{};
          }
          out.push_back(std::move(field));
        }
      }
    }

    void windowRules(std::vector<Setting>& out) {
      Section match{out, compositor, "rules", "match-windows", "window_rule[].match.", Storage::Entry, true};
      match.text("app_id").placeholder("settings.rules.example-app");
      match.text("title").placeholder("settings.rules.example-title");
      match.checks("layout", {}, {"Stacking", "Scrolling", "Dwindle", "Master"}).shape(WireShape::StringOrList);
      match.text("output").placeholder("settings.rules.example-output");
      match.text("workspace").targetsWorkspace();
      match.select("content_type", {"Any", "None", "Photo", "Video", "Game"}, 0);
      match.text("xdg_tag").placeholder("settings.rules.example-tag");
      for (const std::string key :
           {"at_startup", "is_dialog", "is_floating", "is_focused", "is_fullscreen", "is_maximized", "is_pinned",
            "is_scratchpad", "is_cast_target", "is_only_window", "is_alone", "is_maximized_to_edges"}) {
        match.select(key, {"Any", "Yes", "No"}, 0);
      }
      Section rule{out, compositor, "rules", "open-on", "window_rule[].", Storage::Entry};
      rule.text("default_workspace").targetsWorkspace().inEveryRule();
      rule.select("default_output", outputChoices).labels(ChoiceSource::Outputs);
      rule.text("default_scratchpad").control = Control::Scratchpad;
      rule.group = "opening-behavior";
      rule.select("default_floating", inherit).inEveryRule();
      rule.select("default_pinned", inherit);
      rule.select("default_focused", inherit);
      rule.select("default_maximize", inherit);
      rule.select("default_maximize_to_edges", inherit);
      rule.select("default_fullscreen", inherit);
      rule.select("attach_to_parent", inherit, 0);
      rule.select("default_column_display", {"Inherit", "Normal", "Tabbed"}, 0);
      rule.group = "scrolling-layout";
      rule.text("default_scrolling_column");
      rule.optional("default_scrolling_column_order", std::numeric_limits<int>::min(), std::numeric_limits<int>::max());
      rule.percent("default_scrolling_extent", 50, 10, 400);
      rule.optional("default_scrolling_extent_px", 1, 100000);
      rule.group = "size-position";
      rule.percent("default_floating_size.width", 50, 10, 100);
      rule.percent("default_floating_size.height", 50, 10, 100);
      rule.select(
              "default_position.anchor",
              {"Center", "Top", "Bottom", "Left", "Right", "Top left", "Top right", "Bottom left", "Bottom right"}
      )
          .bareInSummary();
      rule.optional("default_position.x", -100000, 100000)
          .pair("window_rule[].default_position.y", "settings.rules.offset");
      rule.optional("default_position.y", -100000, 100000);
      rule.optional("default_floating_size_px.width", 1, 100000)
          .pair("window_rule[].default_floating_size_px.height", "settings.rules.size");
      rule.optional("default_floating_size_px.height", 1, 100000);
      rule.group = "appearance";
      rule.percent("opacity", 100);
      rule.select("title_bar", {"Inherit", "On", "Negotiated", "Forced", "Off"});
      rule.select("shadow", inherit);
      rule.optional("border_width", 0, 100);
      rule.optional("outer_border_width", 0, 100);
      rule.optional("corner_radius", 0, 100);
      rule.text("backdrop_effect");
      rule.text("border_effect");
      rule.select("border_effect_unfocused", inherit);
      rule.text("window_effect");
      rule.group = "border-colors";
      for (const auto* key : {"border_color_focused", "border_color_unfocused", "border_color_outer"}) {
        rule.add(colorPicker(rule.prefix + key, rule.page, rule.group, compositor, ""));
      }
      rule.group = "title-bar";
      rule.optional("title_bar_height", 16, 128);
      rule.text("title_bar_font");
      rule.select("title_bar_title_align", {"Inherit", "Left", "Center", "Right"});
      rule.items("title_bar_buttons", {"Minimize", "Maximize", "Close"}, {"Minimize", "Maximize", "Close"});
      rule.select("title_bar_button_position", {"Inherit", "Left", "Right"});
      rule.optional("title_bar_button_size", -1, 128);
      rule.optional("title_bar_button_padding", -1, 100);
      rule.optional("title_bar_button_corner_radius", -1, 100);
      rule.optional("title_bar_button_gap", 0, 100);
      rule.select("title_bar_button_glyph", {"Inherit", "Always", "Hover", "Never"});
      rule.optional("title_bar_button_glyph_size", -1, 128);
      rule.slider("title_bar_button_glyph_stroke", -100, -100, 1600, 1, " × 0.01 px");
      rule.select("title_bar_button_background", inherit);
      rule.group = "title-bar-colors";
      for (const auto* key :
           {"background", "background_unfocused", "text", "text_unfocused", "close", "close_glyph", "close_glyph_hover",
            "maximize", "maximize_glyph", "maximize_glyph_hover", "minimize", "minimize_glyph",
            "minimize_glyph_hover"}) {
        rule.add(colorPicker(rule.prefix + "title_bar_" + key, rule.page, rule.group, compositor, ""));
      }
      rule.group = "behavior";
      rule.select("background_render", inherit);
      rule.select("windowed_fullscreen", inherit);
      rule.select("focus_on_activate", inherit);
      rule.select("allow_shortcuts_inhibit", inherit);
      rule.select("confine_pointer", inherit, 0);
      rule.select("tearing", inherit, 0);
      rule.select("vrr", {"Inherit", "Disabled", "Always", "Fullscreen"}, 0);
      rule.select("hdr", {"Inherit", "Off", "On", "Auto", "Fullscreen"}, 0);
      rule.percent("touchpad_scroll_factor", 100, 10, 1000);
      rule.group = "privacy-blur";
      rule.select("blur_client_requests", inherit);
      Section layer{out, compositor, "layers", "match-layers", "layer_rule[].", Storage::Entry};
      layer.text("match.namespace").placeholder("settings.rules.example-layer").ruleCondition = true;
      layer.select("match.layer", {"Any", "Background", "Bottom", "Top", "Overlay"}).ruleCondition = true;
      layer.select("match.at_startup", {"Any", "Yes", "No"}).ruleCondition = true;
      for (auto* target : {&rule, &layer}) {
        target->group = "privacy-blur";
        target->select("block_capture", inherit).alwaysInRule = target == &layer;
        target->select("blur", inherit).alwaysInRule = target == &layer;
        target->select("blur_popups", inherit, 0);
        target->select("blur_optimized", inherit, 0);
        target->percent("blur_ignore_alpha", 0, 0, 100);
        target->percent("dim_behind", 0);
      }
    }

    void displaySettings(std::vector<Setting>& out) {
      Section display{out,       compositor,      "displays", "color",
                      "output.", Storage::Output, false,      {Condition::whenTrue("output.enabled")}};
      display.select("color_profile", {"None", "From display (EDID)"});
      display.select("bit_depth", {"8 bit", "10 bit"}).token("8 bit", 8).token("10 bit", 10);
      display.number("sdr_white", 203, 80, 1000, " nits").scale(1);
      display.select("sdr_transfer", {"Gamma 2.2", "sRGB"}, 0);
      display.group = "display-features";
      display.flag("focus_at_startup");
      display.flag("direct_scanout", true);
      display.flag("tearing", false);
      display.text("screen_effect");
      display.text("screen_cast_effect");
    }

    void motionSettings(std::vector<Setting>& out) {
      Section motion{out, compositor, "effects", "desktop-motion", "animation."};
      motion.select("curve", {"Ease out", "Linear", "Ease", "Snappy", "Bounce", "Elastic"})
          .labels(ChoiceSource::AnimationCurves)
          .custom();
      for (const auto& [name, group] : std::initializer_list<std::pair<std::string, std::string>>{
               {"windows_in", "opening-windows"},
               {"windows_out", "closing-windows"},
               {"windows_minimize", "minimizing-windows"},
               {"windows_move", "moving-windows"},
               {"windows_resize", "resizing-windows"},
               {"windows_opacity", "opacity-changes"},
               {"workspaces", "switching-workspaces"},
               {"overview", "overview"},
               {"scratchpad", "scratchpads"},
               {"dialogs", "dialogs"},
               {"layers", "panels"},
               {"dim_unfocused", "inactive-windows"},
               {"border", "window-borders"}
           }) {
        Section animation{out, compositor, "animations", group, "animation." + name + "."};
        if (name != "dialogs" && name != "layers" && name != "dim_unfocused") {
          animation.optional("duration_ms", 1, 10000);
        }
        const StringList curves{"Default", "Ease out", "Linear", "Ease", "Snappy", "Bounce", "Elastic"};
        animation.select("curve", curves).labels(ChoiceSource::AnimationCurves).custom();
        if (name == "overview") {
          animation.select("workspace_curve", curves, 0).labels(ChoiceSource::AnimationCurves).custom();
        }
      }
    }
  } // namespace

  void addCompositorSettings(std::vector<Setting>& out) {
    inputSettings(out);
    workspaceSettings(out);
    windowRules(out);
    displaySettings(out);
    motionSettings(out);
    Section switcher{out, compositor, "overview", "window-switcher", "overview.switcher."};
    switcher.select("style", {"Carousel", "Compact", "Grid", "Icons"});
    switcher.flag("mru");
    switcher.flag("show_caption", true);
    switcher.flag("show_count", true);
    switcher.flag("show_app_icon", true);
    switcher.flag("colorize_icons");
    switcher.flag("show_all_outputs", true);
    switcher.flag("current_workspace_only");
    Section screenshot{out, compositor, "screenshots", "capture-area", "screenshot."};
    screenshot.flag("show_region_hint", true);
    screenshot.flag("show_region_dimensions", true);
  }
} // namespace pollen
