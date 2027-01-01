---
section: Umbriel
config: umbriel
order: 6
icon: mouse
---

# Mouse, cursor and focus

The mouse and [touchpad](input.md#input-touchpad) have separate scrolling preferences. Focus determines which window receives your typing.

## `[input.mouse]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accel_profile` | string |  | `"flat"`, `"adaptive"`, or a custom libinput curve such as `"custom 0.2 0.0 0.5 1.0 2.0"`. |
| `left_handed` | bool |  | Swap the primary and secondary buttons. |
| `natural_scroll` | bool |  | Reverse wheel direction. |
| `scroll_button` | enum |  | Hold `MouseLeft`, `MouseRight`, `MouseMiddle`, `MouseBack` or `MouseForward` to scroll by moving the mouse. |
| `scroll_button_lock` | bool |  | Toggle `scroll_button` scrolling with a press instead of holding. |
| `scroll_factor` | float or table |  | Scroll wheel multiplier from `0.1` to `10.0`. Set each axis separately with `{ horizontal = 2.0, vertical = 1.5 }`. |
| `sensitivity` | float | `0.0` | Pointer speed, -1.0 to 1.0. |

## `[input.focus]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `follows_mouse` | enum | `"off"` | Use `off` to keep focus when the pointer moves, `sloppy` to focus a window on entry or `always` to focus on every pointer movement. |
| `follows_mouse_max_scroll` | float |  | How far, in viewport widths, the layout may scroll to reveal a hovered window. `0.0` allows only fully visible windows. Unset means no limit. |
| `hover_raise_delay_ms` | int | `0` | Milliseconds to stay over a window before raising it, 0 to 10000. Focus still changes immediately. Ignored when hover raising is disabled. |
| `hover_raises` | bool | `true` | Raise the hovered window above its neighbors. `false` keeps hover to focus only. Clicks and keybinds still raise. |
| `refocus_raises` | bool | `true` | Raise the refocused window above its neighbors. Applies on workspace/output switch, layer unfocus, or closing a floating window. `false` keeps refocus to focus only. |

## `[input.cursor]`

Changing the theme or size [in Settings](../../reading.md#make-the-pointer-easier-to-see) also updates that preference for compatible apps on this account, including on other desktops. Resetting a choice restores its previous value unless another app has changed it. Apps that draw their own pointers may need a restart.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `follows_focus` | bool | `false` | Move the cursor to the window focused from the keyboard. |
| `hardware_cursor` | bool | `true` | Use a hardware cursor plane when available. |
| `hide_on_touch` | bool | `true` | Hide the cursor while using the touchscreen. |
| `hide_timeout_ms` | int | `0` | Hide after this many idle milliseconds, up to 3600000. `0` never. |
| `hide_when_typing` | bool | `false` | Hide the cursor after a non-modifier key press. |
| `size` | int | `24` | Cursor size in logical pixels, 1 to 512. |
| `theme` | string | `""` | Xcursor theme. Empty uses the environment default. |
| `warp_on_open` | bool | `false` | Move the cursor to a new window that takes focus as it opens. |

## `[input]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `client_window_drag` | bool | `true` | Allow apps to start a window drag. |
| `middle_click_paste` | bool | `true` | Paste the current text selection with the middle mouse button. |
| `mod_right_double_click` | enum | `"none"` | Action for a double right-click while holding the window modifier: `none` or `maximize`. |
| `tiled_edge_resize` | bool | `false` | Resize tiled windows by dragging a shared edge. |
| `window_drag_toggle` | enum | `"none"` | What the other mouse button does to a window you are dragging: `none`, `floating` to float it or `pinned` to pin it. |
| `x11_input_allow` | bool | `false` | Let any X11 app control the pointer and keyboard without asking. X11 apps report their own names, so this trusts all of them. |

## `[input.drag_edge_scroll]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `delay_ms` | int | `100` | Time in the zone before scrolling starts, 0 to 10000. |
| `enabled` | bool | `true` | Turn edge scrolling on or off. |
| `max_speed` | float | `1500.0` | Peak speed in logical pixels per second, 1.0 to 100000.0. |
| `trigger_zone` | int | `30` | Width of the zone at each end in logical pixels, 1 to 1000. |

## `[input.dwell_click]`

Click by holding the pointer still. Use the [dwell actions](actions.md#system) to choose which button it presses.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `color` | color | `"#7fc8ffa0"` | Color of the progress indicator. |
| `dwell_ms` | int | `500` | How long to hold still before the click, from 1 to 10000 milliseconds. |
| `enabled` | bool | `false` | Turn dwell clicking on. |
| `motion_threshold` | float | `5.0` | How far the pointer may drift before the wait restarts, from 0 to 1000 logical pixels. |
