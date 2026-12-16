#include "setting_fields.h"

#include <array>
#include <string_view>

namespace pollen {
  namespace {
    using namespace fields;
    using namespace std::string_literals;
    constexpr auto compositor = Owner::Compositor;
    const StringList inherit{"Inherit", "Yes", "No"};
    const StringList outputs{"Automatic", "DP-1", "eDP-1"};
    const StringList layouts{"Inherit", "Stacking", "Scrolling", "Dwindle", "Master"};

    void inputSettings(std::vector<Setting>& out) {
      Section keys{out, compositor, "keyboard", "Layout", "general."};
      keys.select(
          "mod_key", "Shortcut modifier", "The main modifier for window and workspace shortcuts.",
          {"Automatic", "Super", "Alt", "Ctrl", "Shift"}
      );
      Section mouse{out, compositor, "pointer", "Button scrolling", "input.mouse."};
      mouse.select(
          "scroll_button", "Scroll with a button", "Hold a button and move the mouse to scroll.",
          {"Device default", "Left", "Right", "Middle", "Back", "Forward"}
      );
      mouse.flag("scroll_button_lock", "Toggle scrolling", "Press the scroll button once to start and again to stop.");
      Section pad{out, compositor, "touchpad", "Touchpad", "input.touchpad."};
      pad.percent("sensitivity", "Pointer speed", "Adjust movement independently of the mouse.", 0, -100, 100);
      pad.select(
          "accel_profile", "Acceleration", "Adaptive moves farther with a faster swipe.",
          {"Device default", "Adaptive", "Flat"}
      );
      pad.flag("disable_on_external_mouse", "Disable with a mouse", "Stop touchpad input while a mouse is connected.");
      pad.flag("left_handed", "Left-handed mode", "Swap the primary and secondary buttons.");
      pad.title = "Tapping & dragging";
      pad.select(
          "click_method", "Physical click", "Use the area you press or the number of fingers touching the pad.",
          {"Device default", "Button areas", "Finger count"}
      );
      pad.select(
          "tap_button_map", "Two-finger tap",
          "Choose which button a two-finger tap sends. Three fingers send the other button.",
          {"Device default", "Right button", "Middle button"}
      );
      pad.flag(
          "tap_and_drag", "Tap and drag", "Tap twice and hold the second tap to move a window or select text.", true
      );
      pad.select(
          "drag_lock", "Drag lock", "Keep dragging while you lift and reposition your finger.",
          {"Device default", "Off", "Briefly", "Until the next tap"}
      );
      pad.title = "Scrolling";
      pad.select(
          "scroll_method", "Scroll method", "Choose how to scroll without moving the pointer.",
          {"Device default", "Two fingers", "Edge", "Off"}
      );
      for (const std::string page : {"pointer", "touchpad"}) {
        Section scroll{
            out, compositor, page, "Scrolling",
            page == "pointer" ? "input.mouse.scroll_factor." : "input.touchpad.scroll_factor."
        };
        scroll.percent("vertical", "Vertical speed", "Adjust up and down scrolling.", 100, 10, 1000);
        scroll.percent("horizontal", "Horizontal speed", "Adjust sideways scrolling.", 100, 10, 1000);
      }
      Section pointer{out, compositor, "pointer", "Drag edge scroll", "input."};
      pointer.number(
          "drag_edge_scroll.max_speed", "Maximum speed", "Limit how fast the workspace scrolls during a drag.", 1500, 1,
          100000, " px/s"
      );
      pointer.title = "Focus";
      pointer.optional(
          "focus.follows_mouse_max_scroll", "Focus scroll limit", "Limit scrolling when focus follows the pointer.", 0,
          100
      );
      Section tablet{out, compositor, "tablet", "Tablet", "input.tablet."};
      tablet.text(
          "calibration_matrix", "Calibration matrix",
          "Six numbers for the tablet transform. Leave blank for the device default."
      );
      for (const std::string edge : {"top_left", "top_right", "bottom_left", "bottom_right"}) {
        auto label = edge.starts_with("top") ? "Top "s : "Bottom "s;
        label += edge.ends_with("left") ? "left" : "right";
        Section corner{out, compositor, "gestures", label + " corner", "hot_corners." + edge + "."};
        corner.flag("enabled", "Enable corner", "Trigger an action when the pointer rests in this corner.");
        corner.select(
            "action", "Action", "Choose what opens here.", {"None", "Workspace overview", "Window overview", "Launcher"}
        );
        corner.number(
            "delay_ms", "Activation delay", "How long the pointer must stay in the corner.", 500, 0, 10000, " ms"
        );
      }
      Section device{out, compositor, "devices", "Device", "input.device[]."};
      device.text("name", "Device name", "Match a specific keyboard, mouse or touchpad.");
      device.select("enabled", "Accept input", "Override the default for this device.", inherit);
      device.title = "Pointer";
      device.optional("sensitivity", "Pointer speed (%)", "Use a separate speed for this device.", -100, 100);
      device.select("accel_profile", "Acceleration", "", {"Inherit", "Adaptive", "Flat"});
      device.select("left_handed", "Left-handed mode", "", inherit);
      device.select("natural_scroll", "Natural scrolling", "", inherit);
      device.select("scroll_button", "Scroll button", "", {"Inherit", "Left", "Right", "Middle", "Back", "Forward"}, 0);
      device.select("scroll_button_lock", "Toggle scrolling", "", inherit, 0);
      device.title = "Touchpad";
      device.select("tap", "Tap to click", "", inherit);
      device.select("tap_and_drag", "Tap and drag", "", inherit);
      device.select("drag_lock", "Drag lock", "", {"Inherit", "Off", "Briefly", "Until the next tap"});
      device.select("click_method", "Physical click", "", {"Inherit", "Button areas", "Finger count"});
      device.select("scroll_method", "Scroll method", "", {"Inherit", "Two fingers", "Edge", "Off"});
      device.select("tap_button_map", "Two-finger tap", "", {"Inherit", "Right button", "Middle button"});
      device.select("disable_while_typing", "Disable while typing", "", inherit);
      device.title = "Keyboard";
      device.text("layout", "Keyboard layout", "Use a layout code such as us or de.");
      device.optional("repeat_delay", "Repeat delay (ms)", "", 0, 10000);
      device.optional("repeat_rate", "Repeats per second", "", 0, 1000);
      device.text("model", "Keyboard model", "");
      device.text("variant", "Layout variant", "");
      device.text("options", "Extra XKB options", "");
    }

    void workspaceSettings(std::vector<Setting>& out) {
      Section stacking{out, compositor, "layout", "Stacking layout", "layout.stacking.drop_zone_actions."};
      for (const auto& [edge, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"top", "Top"},
               {"right", "Right"},
               {"bottom", "Bottom"},
               {"left", "Left"},
               {"top_left", "Top left"},
               {"top_right", "Top right"},
               {"bottom_left", "Bottom left"},
               {"bottom_right", "Bottom right"}
           }) {
        stacking.select(
            edge, label, "", {edge.contains('_') ? "Snap to quarter" : "Snap to half", "Maximize", "Do nothing"}
        );
      }
      Section layout{out, compositor, "layout", "Window behavior", "layout."};
      layout.items(
          "new_exits_fullscreen", "Leave fullscreen for", "Choose which new windows should interrupt fullscreen.", {},
          {"Tiled", "Floating", "Pinned"}
      );
      layout.items(
          "extent_presets", "Window width presets", "Widths to cycle through as fractions of the work area.",
          {"0.333", "0.5", "0.667"}, {}
      );
      Section decor{out, compositor, "decorations", "Title bar", "appearance.title_bar."};
      decor.items(
          "buttons", "Window buttons", "Drag to reorder the controls on the title bar.",
          {"Minimize", "Maximize", "Close"}, {"Minimize", "Maximize", "Close"}
      );
      Section output{out, compositor, "workspaces", "Per-monitor setup", "output."};
      output.optional(
          "layout.scrolling.default_extent_fraction", "Column width (%)",
          "Override the initial column width on this screen.", 10, 400
      );
      Section workspace{out, compositor, "workspace-rules", "Workspace", "workspace[]."};
      workspace.text("name", "Workspace name", "Use a name such as Code or Media.");
      workspace.select("output", "Match display", "Limit this rule to one display.", outputs);
      workspace.optional("index", "Workspace number", "Match a numbered position on a display.", 1, 64);
      workspace.select(
          "home_output", "Home display", "Move this workspace back when that display reconnects.", outputs
      );
      workspace.select(
          "persistent", "Keep when empty", "Keep a named workspace even after its last window closes.", inherit
      );
      workspace.optional("order", "Sort order", "Lower numbers appear first.", -100000, 100000);
      Section pad{out, compositor, "scratchpads", "Scratchpad", "scratchpad[]."};
      pad.text("name", "Scratchpad name", "Use this name when assigning a shortcut or window rule.");
      pad.text(
          "spawn_when_empty", "Open when empty",
          "Command to start when showing an empty scratchpad. Never run in this preview."
      );
      pad.flag("hide_when_empty", "Hide when empty", "Dismiss the scratchpad when its last window closes.");
      pad.flag("capture_launches", "Collect new windows", "Place new windows in the active scratchpad.", true);
      pad.flag("sticky", "Keep visible", "Keep this scratchpad open when changing workspaces.");
      pad.flag("modal", "Keep focus inside", "Limit focus to scratchpad windows while open.", true);
      pad.flag(
          "proportional_size", "Scale floating windows", "Preserve their relative size when moving between displays.",
          false
      );
      for (const auto* section : {&workspace, &pad}) {
        Section custom{out, compositor, section->page, "Window layout", section->prefix + "layout."};
        custom.select("mode", "Layout", "Override the desktop layout for these windows.", layouts);
        custom.optional("gap", "Window gaps (px)", "Set a different space between windows.", 0, 100);
        custom.select("stacking.drop_zones", "Snap to edges", "", inherit);
        custom.optional("master.default_width_fraction", "Main window width (%)", "", 10, 90);
        custom.select("master.position", "Main window position", "", {"Inherit", "Left", "Center", "Right"}, 0);
        custom.optional("scrolling.default_extent_fraction", "New column width (%)", "", 10, 400);
        custom.select("dwindle.preserve_split", "Keep split direction", "", inherit, 0);
      }
    }

    void windowRules(std::vector<Setting>& out) {
      Section match{out, compositor, "rules", "Match windows", "window_rule[].match."};
      match.text("app_id", "Application ID", "Match the application identifier, such as org.gnome.Calculator.");
      match.text("title", "Window title", "Leave blank to match any title.");
      match.select("layout", "Layout", "", {"Any", "Stacking", "Scrolling", "Dwindle", "Master"});
      match.select("output", "Display", "", {"Any", "DP-1", "eDP-1"});
      match.select("content_type", "Content type", "", {"Any", "None", "Photo", "Video", "Game"}, 0);
      match.text("xdg_tag", "Window tag", "");
      for (const auto& [key, label] : std::initializer_list<std::pair<std::string, std::string>>{
               {"at_startup", "At startup"},
               {"is_dialog", "Dialog"},
               {"is_floating", "Floating"},
               {"is_focused", "Focused"},
               {"is_fullscreen", "Fullscreen"},
               {"is_maximized", "Maximized"},
               {"is_pinned", "Pinned"},
               {"is_scratchpad", "In a scratchpad"},
               {"is_cast_target", "Being shared"},
               {"is_only_window", "Only window"},
               {"is_alone", "Alone in layout"},
               {"is_maximized_to_edges", "Maximized to edges"}
           }) {
        match.select(key, label, "", {"Any", "Yes", "No"}, 0);
      }
      Section rule{out, compositor, "rules", "Open on", "window_rule[]."};
      rule.text("default_workspace", "Workspace", "Enter a name or number.");
      rule.select("default_output", "Display", "", outputs);
      rule.text("default_scratchpad", "Scratchpad", "Enter a scratchpad name.");
      rule.title = "Opening behavior";
      rule.select("default_floating", "Open floating", "", inherit);
      rule.select("default_pinned", "Pin across workspaces", "", inherit);
      rule.select("default_focused", "Take focus", "", inherit);
      rule.select("default_maximize", "Open maximized", "", inherit);
      rule.select("default_fullscreen", "Open fullscreen", "", inherit);
      rule.select("attach_to_parent", "Attach dialogs", "", inherit, 0);
      rule.select("default_column_display", "Column style", "", {"Inherit", "Normal", "Tabbed"}, 0);
      rule.title = "Size & position";
      rule.select(
          "default_position.anchor", "Anchor", "",
          {"Center", "Top", "Bottom", "Left", "Right", "Top left", "Top right", "Bottom left", "Bottom right"}
      );
      rule.optional("default_position.x", "Horizontal offset (px)", "", -100000, 100000);
      rule.optional("default_position.y", "Vertical offset (px)", "", -100000, 100000);
      rule.optional("default_floating_size_px.width", "Width (px)", "", 1, 100000);
      rule.optional("default_floating_size_px.height", "Height (px)", "", 1, 100000);
      rule.title = "Appearance";
      rule.percent("opacity", "Opacity", "", 100);
      rule.select("title_bar", "Title bar", "", {"Inherit", "On", "Negotiated", "Forced", "Off"});
      rule.select("shadow", "Shadow", "", inherit);
      rule.optional("border_width", "Border width (px)", "", 0, 100);
      rule.optional("corner_radius", "Corner radius (px)", "", 0, 100);
      rule.text("border_effect", "Border effect", "Preset name");
      rule.text("window_effect", "Window effect", "Preset name");
      rule.title = "Behavior";
      rule.select("focus_on_activate", "Allow focus requests", "", inherit);
      rule.select("allow_shortcuts_inhibit", "Allow shortcut inhibition", "", inherit);
      rule.select("confine_pointer", "Confine pointer", "", inherit, 0);
      rule.select("tearing", "Allow tearing", "", inherit, 0);
      rule.select("vrr", "Variable refresh rate", "", {"Inherit", "Disabled", "Always", "Fullscreen"}, 0);
      rule.select("hdr", "HDR", "", {"Inherit", "Off", "On", "Auto", "Fullscreen"}, 0);
      rule.percent("touchpad_scroll_factor", "Touchpad scrolling", "", 100, 10, 1000);
      Section layer{out, compositor, "layers", "Match panels", "layer_rule[]."};
      layer.text("match.namespace", "Layer namespace", "Match a panel, bar or overlay by its Wayland namespace.");
      layer.select("match.layer", "Layer", "", {"Any", "Background", "Bottom", "Top", "Overlay"});
      layer.select("match.at_startup", "At startup", "", {"Any", "Yes", "No"});
      for (auto* target : {&rule, &layer}) {
        target->title = "Privacy & blur";
        target->select(
            "block_capture", "Hide from screen capture",
            "Exclude matching content from screenshots and screen sharing.", inherit
        );
        target->select("blur", "Background blur", "", inherit);
        target->select("blur_popups", "Blur popups", "", inherit, 0);
        target->select("blur_optimized", "Optimize blur", "", inherit, 0);
        target->percent("blur_ignore_alpha", "Ignore transparent pixels", "Skip pixels below this opacity.", 0, 0, 100);
        target->percent("dim_behind", "Dim the background", "", 0);
      }
    }

    void displaySettings(std::vector<Setting>& out) {
      Section display{out, compositor, "displays", "Color", "output."};
      display.select(
          "color_profile", "Color profile", "Use the display’s built-in color information.",
          {"None", "From display (EDID)"}
      );
      display.select("bit_depth", "Color depth", "Bits per color channel.", {"8 bit", "10 bit"});
      display.number(
          "sdr_white", "SDR white level", "Set the brightness of white for standard content in HDR.", 203, 80, 1000,
          " nits"
      );
      display.select(
          "sdr_transfer", "SDR transfer curve", "Choose how standard content is mapped to the display.",
          {"Gamma 2.2", "sRGB"}, 0
      );
      display.title = "Display features";
      display.flag("focus_at_startup", "Focus at startup", "Start the session on this display.");
      display.flag("direct_scanout", "Direct scanout", "Let compatible fullscreen apps present frames directly.", true);
      display.flag("tearing", "Allow tearing", "Reduce latency for apps requesting asynchronous presentation.", false);
      display.text("screen_effect", "Screen effect", "Override the desktop effect preset on this display.");
      display.text("screen_cast_effect", "Sharing effect", "Use a different preset when sharing this display.");
    }

    void motionSettings(std::vector<Setting>& out) {
      Section motion{out, compositor, "effects", "Desktop motion", "animation."};
      motion.select(
          "curve", "Animation curve", "Choose how movement speeds up and slows down.",
          {"Ease out", "Linear", "Ease", "Snappy", "Bounce", "Elastic"}
      );
      for (const auto& [name, group] : std::initializer_list<std::pair<std::string, std::string>>{
               {"windows_in", "Opening windows"},
               {"windows_out", "Closing windows"},
               {"windows_minimize", "Minimizing windows"},
               {"windows_move", "Moving windows"},
               {"windows_resize", "Resizing windows"},
               {"windows_opacity", "Opacity changes"},
               {"workspaces", "Switching workspaces"},
               {"overview", "Overview"},
               {"scratchpad", "Scratchpads"},
               {"dialogs", "Dialogs"},
               {"layers", "Panels"},
               {"dim_unfocused", "Inactive windows"},
               {"border", "Window borders"}
           }) {
        Section animation{out, compositor, "animations", group, "animation." + name + "."};
        if (name != "dialogs" && name != "layers" && name != "dim_unfocused") {
          animation.optional("duration_ms", "Duration (ms)", "Use a custom time for this transition.", 1, 10000);
        }
        const StringList curves{"Default", "Ease out", "Linear", "Ease", "Snappy", "Bounce", "Elastic"};
        animation.select("curve", "Curve", "", curves);
        if (name == "overview") {
          animation.select("workspace_curve", "Workspace curve", "", curves, 0);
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
  }
} // namespace pollen
