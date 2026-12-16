---
section: Umbriel reference
config: umbriel
order: 6
icon: mouse
label: Mouse and focus
---

# Mouse, cursor and focus

The mouse and [touchpad](input.md#input-touchpad) have separate scrolling preferences. Focus determines which window receives your typing.

## `[input.mouse]`

| Key | What it controls |
| --- | --- |
| `accel_profile` | `"flat"`, `"adaptive"`, or a custom libinput curve such as `"custom 0.2 0.0 0.5 1.0 2.0"`. |
| `left_handed` | Swap the primary and secondary buttons. |
| `natural_scroll` | Reverse wheel direction. |
| `scroll_button` | Hold `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack` or `MouseForward` to scroll by moving the mouse. |
| `scroll_button_lock` | Toggle `scroll_button` scrolling with a press instead of holding. |
| `scroll_factor` | Scroll wheel multiplier from `0.1` to `10.0`. Set each axis separately with `{ horizontal = 2.0, vertical = 1.5 }`. |
| `sensitivity` | Pointer speed, -1.0 to 1.0. |

## `[input.focus]`

| Key | What it controls |
| --- | --- |
| `follows_mouse` | Use `off` to keep focus when the pointer moves, `sloppy` to focus a window on entry or `always` to focus on every pointer movement. |
| `follows_mouse_max_scroll` | How far, in viewport widths, the layout may scroll to reveal a hovered window. `0.0` allows only fully visible windows. Unset means no limit. |
| `hover_raise_delay_ms` | Milliseconds to stay over a window before raising it, 0 to 10000. Focus still changes immediately. Ignored when hover raising is disabled. |
| `hover_raises` | Raise the hovered window above its neighbors. `false` keeps hover to focus only. Clicks and keybinds still raise. |
| `refocus_raises` | Raise the refocused window above its neighbors. Applies on workspace/output switch, layer unfocus, or closing a floating window. `false` keeps refocus to focus only. |

## `[input.cursor]`

| Key | What it controls |
| --- | --- |
| `follows_focus` | Move the cursor to the window focused from the keyboard. |
| `hardware_cursor` | Use a hardware cursor plane when available. |
| `hide_on_touch` | Hide the cursor while using the touchscreen. |
| `hide_timeout_ms` | Hide after this many idle milliseconds, up to 3600000. `0` never. |
| `hide_when_typing` | Hide the cursor after a non-modifier key press. |
| `size` | Cursor size in logical pixels, 1 to 512. |
| `theme` | Xcursor theme. Empty uses the environment default. |
| `warp_on_open` | Move the cursor to a new window that takes focus as it opens. |

## `[input]`

| Key | What it controls |
| --- | --- |
| `client_window_drag` | Allow apps to start a window drag. |
| `mod_right_double_click` | Action for a double right-click while holding the window modifier. |
| `tiled_edge_resize` | Resize tiled windows by dragging a shared edge. |
| `window_drag_toggle` | Change the window state when dropping a window. |

## `[input.drag_edge_scroll]`

| Key | What it controls |
| --- | --- |
| `delay_ms` | Time in the zone before scrolling starts, 0 to 10000. |
| `enabled` | Turn edge scrolling on or off. |
| `max_speed` | Peak speed in logical pixels per second, 1.0 to 100000.0. |
| `trigger_zone` | Width of the zone at each end in logical pixels, 1 to 1000. |
