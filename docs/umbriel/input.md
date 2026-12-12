---
program: Umbriel
section: Configuration
order: 90
icon: mouse
---

# Input devices

Choose keyboard layouts and adjust touchpad behavior in your Umbriel configuration file.

## Switch keyboard layouts

To alternate between US and German keyboards with Alt+Shift, use these values under the keyboard section.

```toml
[input.keyboard]
layout = "us,de"
options = "grp:alt_shift_toggle"
```

Run `umbriel keyboard-layouts` to see which layouts are available. An asterisk marks the active one.

## Remember a layout per window

Set `track_layout = "window"` in the same section to switch layouts when you change focus. New windows start with the first layout in your list. Reloading the configuration clears the remembered choices.

## Adjust the touchpad

This example enables tap to click and natural scrolling, and ignores touchpad input while you type.

```toml
[input.touchpad]
tap = true
natural_scroll = true
disable_while_typing = true
```

Leave out a setting to keep the device default. To change the action attached to a key combination, see [Keyboard shortcuts](keybinds.md).
