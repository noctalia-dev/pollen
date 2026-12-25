---
section: Umbriel
config: umbriel
order: 6
icon: mouse
label: Mouse and focus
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

In **Settings → Look & Feel → Appearance**, choose a pointer theme and size. Umbriel applies changes immediately. Choose **System default** to follow the environment. The picker shows the inherited theme and its preview when available.

Themes with the same display name appear once. The preview uses the exact folder selected in Umbriel. Choose **Custom** to enter a different folder name or an unlisted theme.

If the theme provides several sizes for its default pointer, use **−** and **+** to move between them or type a size from 1 to 512. Settings disables the field when it finds only one size or none. Changing themes keeps your saved size.

Changing the theme or size in Settings also updates that preference for compatible apps on this account, including on other desktops. Resetting a choice restores its previous value unless another app has changed it. Apps that draw their own pointers may need a restart.

To hide the pointer while typing, expand **Input & Shortcuts → Mouse & Pointer**.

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
| `mod_right_double_click` | enum | `"none"` | Action for a double right-click while holding the window modifier. |
| `tiled_edge_resize` | bool | `false` | Resize tiled windows by dragging a shared edge. |
| `window_drag_toggle` | enum | `"none"` | Change the window state when dropping a window. |

## `[input.drag_edge_scroll]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `delay_ms` | int | `100` | Time in the zone before scrolling starts, 0 to 10000. |
| `enabled` | bool | `true` | Turn edge scrolling on or off. |
| `max_speed` | float | `1500.0` | Peak speed in logical pixels per second, 1.0 to 100000.0. |
| `trigger_zone` | int | `30` | Width of the zone at each end in logical pixels, 1 to 1000. |
