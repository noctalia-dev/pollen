// Generated from Umbriel's packaged examples/config.toml.
R"toml(
[general]
[appearance.blur]
radius = 3

[input.keyboard]
numlock_toggle = true

[keybinds]
Mod = "spawn noctalia msg panel-toggle launcher"
"Mod+Escape" = "session-quit"
"Mod+Left" = "window-focus-left"
"Mod+Down" = "window-focus-down"
"Mod+Up" = "window-focus-up"
"Mod+Right" = "window-focus-right"
"Mod+H" = "window-focus-left"
"Mod+J" = "window-focus-down"
"Mod+K" = "window-focus-up"
"Mod+L" = "window-focus-right"
"Mod+F1" = "window-focus-next"
"Mod+Shift+Left" = "column-move-left"
"Mod+Shift+Down" = "window-move-down"
"Mod+Shift+Up" = "window-move-up"
"Mod+Shift+Right" = "column-move-right"
"Mod+R" = "window-cycle-primary-extent"
"Mod+Shift+R" = "window-cycle-primary-extent-back"
"Mod+Minus" = "window-modify-primary-extent -0.02"
"Mod+Equal" = "window-modify-primary-extent +0.02"
"Mod+Ctrl+Minus" = "window-modify-secondary-extent -0.02"
"Mod+Ctrl+Equal" = "window-modify-secondary-extent +0.02"
"Mod+Comma" = "window-consume-left"
"Mod+Period" = "window-consume-right"
"Mod+Ctrl+Comma" = "window-consume-from-left"
"Mod+Ctrl+Period" = "window-consume-from-right"
"Mod+Alt+Right" = "column-focus-tab-next"
"Mod+Alt+Left" = "column-focus-tab-previous"
"Mod+WheelUp" = "window-focus-left"
"Mod+WheelDown" = "window-focus-right"
"Mod+Ctrl+WheelUp" = "zoom-in"
"Mod+Ctrl+WheelDown" = "zoom-out"
"Mod+1" = "workspace-switch --index 1"
"Mod+2" = "workspace-switch --index 2"
"Mod+3" = "workspace-switch --index 3"
"Mod+4" = "workspace-switch --index 4"
"Mod+5" = "workspace-switch --index 5"
"Mod+6" = "workspace-switch --index 6"
"Mod+7" = "workspace-switch --index 7"
"Mod+8" = "workspace-switch --index 8"
"Mod+9" = "workspace-switch --index 9"
"Mod+Shift+1" = "window-move-to-workspace --index 1"
"Mod+Shift+2" = "window-move-to-workspace --index 2"
"Mod+Shift+3" = "window-move-to-workspace --index 3"
"Mod+Shift+4" = "window-move-to-workspace --index 4"
"Mod+Shift+5" = "window-move-to-workspace --index 5"
"Mod+Shift+6" = "window-move-to-workspace --index 6"
"Mod+Shift+7" = "window-move-to-workspace --index 7"
"Mod+Shift+8" = "window-move-to-workspace --index 8"
"Mod+Shift+9" = "window-move-to-workspace --index 9"
"Mod+Space" = "scratchpad-toggle"
"Mod+Tab" = "scratchpad-focus-next"

[keybinds."Mod+Return"]
action = "spawn kitty"
repeat = false

[keybinds."Mod+Q"]
action = "window-close"
repeat = false

[keybinds."Mod+Shift+Escape"]
action = "shortcuts-inhibit-toggle"
allow_when_inhibited = true
repeat = false

[keybinds.XF86AudioRaiseVolume]
action = "spawn noctalia msg volume-up"
allow_when_locked = true

[keybinds.XF86AudioLowerVolume]
action = "spawn noctalia msg volume-down"
allow_when_locked = true

[keybinds.XF86AudioMute]
action = "spawn noctalia msg volume-mute"
allow_when_locked = true
repeat = false

[keybinds.XF86AudioPlay]
action = "spawn noctalia msg media toggle"
allow_when_locked = true
repeat = false

[keybinds.XF86AudioNext]
action = "spawn noctalia msg media next"
allow_when_locked = true

[keybinds.XF86AudioPrev]
action = "spawn noctalia msg media previous"
allow_when_locked = true

[keybinds.XF86MonBrightnessUp]
action = "spawn noctalia msg brightness-up"
allow_when_locked = true

[keybinds.XF86MonBrightnessDown]
action = "spawn noctalia msg brightness-down"
allow_when_locked = true

[keybinds."Mod+T"]
action = "window-toggle-floating"
repeat = false

[keybinds."Mod+Shift+T"]
action = "window-focus-switch-floating"
repeat = false

[keybinds."Mod+P"]
action = "window-toggle-pinned"
repeat = false

[keybinds."Mod+M"]
action = "window-toggle-maximize-to-edges"
repeat = false

[keybinds."Mod+F"]
action = "window-toggle-fullscreen"
repeat = false

[keybinds."Mod+Ctrl+F"]
action = "window-toggle-maximize"
repeat = false

[keybinds."Mod+Alt+F"]
action = "window-toggle-windowed-fullscreen"
repeat = false

[keybinds."Mod+W"]
action = "column-toggle-tabbed"
repeat = false

[keybinds."Mod+O"]
action = "overview-toggle"
repeat = false

[keybinds."Mod+Shift+Space"]
action = "window-move-to-scratchpad"
repeat = false

[keybinds."Mod+Ctrl+Space"]
action = "window-restore-from-scratchpad"
repeat = false

[layout]
extent_presets = [ 0.333, 0.5, 0.667 ]

[layout.stacking]
[layout.scrolling]
default_extent_fraction = 0.5

[[window_rule]]
blur = true

[[window_rule]]
default_floating = true

[window_rule.match]
app_id = "^dev.noctalia.Noctalia$"

[window_rule.default_floating_size_px]
width = 1020
height = 900

[[window_rule]]
default_floating = true

[window_rule.match]
app_id = "^dev.noctalia.UmbrielSharePicker$"

[window_rule.default_floating_size_px]
width = 800
height = 600

[[window_rule]]
default_floating = true

[window_rule.match]
app_id = "^dev.noctalia.UmbrielShortcuts$"

[window_rule.default_floating_size_px]
width = 940
height = 640

[[window_rule]]
default_floating = true
default_maximize = false

[window_rule.match]
title = "^(Picture-in-Picture|Picture in picture)$"

[window_rule.default_position]
x = 20
y = 20
anchor = "bottom_right"

[[window_rule]]
default_focused = false
default_pinned = true

[window_rule.match]
title = "^notificationtoasts_.+_desktop"

[window_rule.default_position]
x = 0
y = 0
anchor = "bottom_right"

[[layer_rule]]
blur = true
blur_ignore_alpha = 0.4
blur_popups = true

[layer_rule.match]
namespace = "^noctalia-(bar-[^\"]+|notification|dock|panel|attached-panel|osd|desktop-widget-[^\"]*)$"

[[layer_rule]]
blur_optimized = false

[layer_rule.match]
namespace = "^noctalia-(notification|dock|panel|attached-panel|osd)$"

[hot_corners.top_left]
enabled = true
delay_ms = 500
action = "overview-open"
)toml"
