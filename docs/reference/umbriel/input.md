---
section: Umbriel
config: umbriel
order: 5
icon: keyboard
---

# Keyboard, touchpad and touch

For global key combinations, see [shortcuts and hot corners](shortcuts.md). For mouse buttons and pointer speed, see [mouse and focus](pointer.md).

## `[input.keyboard]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `layout` | string | `""` | XKB layouts, comma-separated for several. Empty uses the system keymap. |
| `model` | string | `""` | XKB keyboard model. |
| `numlock_toggle` | bool | `false` | Turn NumLock on for the first keyboard. |
| `options` | string | `""` | XKB options, such as `caps:escape` or `compose:ralt`. |
| `repeat_delay` | int | `600` | Milliseconds before a held key repeats, 0 to 10000. |
| `repeat_rate` | int | `25` | Key repeats per second, 0 to 1000. `0` disables repeat. |
| `track_layout` | enum | `"global"` | `"global"` for one layout for the session, or `"window"` to remember the layout per focused window. |
| `variant` | string | `""` | XKB variants, one per layout. |

## `[input.touchpad]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accel_profile` | string |  | `"flat"`, `"adaptive"`, or a custom curve, as for the mouse. |
| `click_method` | enum |  | `"button_areas"` or `"clickfinger"`. |
| `disable_on_external_mouse` | bool |  | Ignore the touchpad while an external mouse is connected. |
| `disable_while_typing` | bool |  | Ignore the touchpad during keyboard input. |
| `drag_lock` | enum |  | After a tap and drag, use `off` to release immediately, `timeout` for a short delay or `sticky` to hold until the next tap. |
| `enabled` | bool | `true` | Enable touchpad input. |
| `left_handed` | bool |  | Swap the primary and secondary buttons. |
| `natural_scroll` | bool |  | Reverse scrolling and the content direction of `"workspaces"` swipes. |
| `scroll_factor` | float or table |  | Scroll multiplier from `0.1` to `10.0`. Set each axis separately with `{ horizontal = 2.0, vertical = 1.5 }`. |
| `scroll_method` | enum |  | `"two_finger"`, `"edge"`, or `"none"`. |
| `sensitivity` | float |  | Pointer speed, -1.0 to 1.0. |
| `tap` | bool | `true` | Tap to click. |
| `tap_and_drag` | bool |  | Keep dragging after a tap when the finger stays down and moves. |
| `tap_button_map` | enum |  | Assign one-, two- and three-finger taps using `left_right_middle` or `left_middle_right`. |

## Touchpad gestures

Use `[input.touchpad.gestures.three_finger]` and `[input.touchpad.gestures.four_finger]` to assign `up`, `down`, `left` and `right`. Choose `workspaces`, `overview`, `overview_spread` or `none` for each direction.

| Direction | Three fingers | Four fingers |
| --- | --- | --- |
| `up` | `workspaces` | `overview` |
| `down` | `workspaces` | `overview_spread` |
| `left`, `right` | `workspaces` | `none` |

Both tables also accept a pinch.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `pinch` | enum | `"none"` | Choose `zoom`, `overview`, `overview_spread` or `none`. |
| `pinch_multiplier` | float | `1.0` | Zoom speed from 0 to 10. Values above 1 zoom faster and `0` holds the zoom still. |

## `[input.touch]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | Enable or disable touch input. |
| `map_to_output` | string | `""` | Confine touch input to a connector or monitor name. |

## `[input.tablet]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `calibration_matrix` | float array |  | Pass a six-number calibration matrix to libinput. |
| `enabled` | bool | `true` | Enable tablet and pad input. |
| `left_handed` | bool | `false` | Flip the tablet orientation. |
| `map_to_focused_output` | bool | `false` | Follow the output holding keyboard focus. |
| `map_to_focused_window` | bool | `false` | Map the tablet area to the focused window. |
| `map_to_output` | string | `""` | Confine the tablet to a connector or monitor name. |

## `[[input.device]]`

Use a separate entry for each device. Set `name` to the exact device name, including capital letters, shown by `libinput list-devices`. Anything you leave out follows the shared keyboard, touchpad or mouse settings.

```toml
[[input.device]]
name = "Logitech MX Master 3"
sensitivity = -0.3
natural_scroll = true
```

| Devices | Keys |
| --- | --- |
| All | `name`, `enabled` |
| Keyboards | `layout`, `variant`, `model`, `options`, `repeat_delay` (100 to 2000), `repeat_rate` (0 to 100) |
| Pointers and touchpads | `accel_profile`, `sensitivity`, `left_handed`, `natural_scroll`, `scroll_method`, `scroll_button`, `scroll_button_lock` |
| Touchpads | `tap`, `tap_and_drag`, `tap_button_map`, `drag_lock`, `click_method`, `disable_while_typing` |
