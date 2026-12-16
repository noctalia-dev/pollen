---
section: Umbriel reference
config: umbriel
order: 5
icon: keyboard
label: Keyboard and touch
---

# Keyboard, touchpad and touchscreens

For global key combinations, see [shortcuts and hot corners](shortcuts.md). For mouse buttons and pointer speed, see [mouse and focus](pointer.md).

## `[input.keyboard]`

| Key | What it controls |
| --- | --- |
| `layout` | XKB layouts, comma-separated for several. Empty uses the system keymap. |
| `model` | XKB keyboard model. |
| `numlock_toggle` | Turn NumLock on for the first keyboard. |
| `options` | XKB options, such as `caps:escape` or `compose:ralt`. |
| `repeat_delay` | Milliseconds before a held key repeats, 0 to 10000. |
| `repeat_rate` | Key repeats per second, 0 to 1000. `0` disables repeat. |
| `track_layout` | `"global"` for one layout for the session, or `"window"` to remember the layout per focused window. |
| `variant` | XKB variants, one per layout. |

## `[input.touchpad]`

| Key | What it controls |
| --- | --- |
| `accel_profile` | `"flat"`, `"adaptive"`, or a custom curve, as for the mouse. |
| `click_method` | `"button_areas"` or `"clickfinger"`. |
| `disable_on_external_mouse` | Ignore the touchpad while an external mouse is connected. |
| `disable_while_typing` | Ignore the touchpad during keyboard input. |
| `drag_lock` | After a tap and drag, use `off` to release immediately, `timeout` for a short delay or `sticky` to hold until the next tap. |
| `enabled` | Enable touchpad input. |
| `left_handed` | Swap the primary and secondary buttons. |
| `natural_scroll` | Reverse scrolling and the content direction of `"workspaces"` swipes. |
| `scroll_factor` | Scroll multiplier from `0.1` to `10.0`. Set each axis separately with `{ horizontal = 2.0, vertical = 1.5 }`. |
| `scroll_method` | `"two_finger"`, `"edge"`, or `"none"`. |
| `sensitivity` | Pointer speed, -1.0 to 1.0. |
| `tap` | Tap to click. |
| `tap_and_drag` | Keep dragging after a tap when the finger stays down and moves. |
| `tap_button_map` | Assign one-, two- and three-finger taps using `left_right_middle` or `left_middle_right`. |

## Touchpad gestures

Use `[input.touchpad.gestures.three_finger]` and `[input.touchpad.gestures.four_finger]` to assign `up`, `down`, `left` and `right`. Choose `workspaces`, `overview`, `overview_spread` or `none` for each direction.

## `[input.touch]`

| Key | What it controls |
| --- | --- |
| `enabled` | Enable or disable touch input. |
| `map_to_output` | Confine touch input to a connector or monitor name. |

## `[input.tablet]`

| Key | What it controls |
| --- | --- |
| `calibration_matrix` | Pass a six-number calibration matrix to libinput. |
| `enabled` | Enable tablet and pad input. |
| `left_handed` | Flip the tablet orientation. |
| `map_to_focused_output` | Follow the output holding keyboard focus. |
| `map_to_focused_window` | Map the tablet area to the focused window. |
| `map_to_output` | Confine the tablet to a connector or monitor name. |

## `[[input.device]]`

Use a separate entry for each device. Set `name` to the exact device name, including capital letters, shown by `libinput list-devices`.
