---
section: Reference
order: 1
icon: book
label: Find a setting
---

# Configuration reference

Choose a table below or press **Ctrl + K** to look up a setting. Try `clipboard_auto_paste` or include the table name with `shell.clipboard_auto_paste`. For help using the desktop, see the [task guides](../README.md).

## Which program reads the setting?

- **Noctalia** controls the bar, dock, panels, desktop widgets and services. Use the tables below.
- **Umbriel** controls [window layouts](../../umbriel/layout.md), [workspaces](../../umbriel/workspaces-configuration.md), [displays](../../umbriel/outputs.md), [input](../../umbriel/input.md) and [global shortcuts](../../umbriel/keybinds.md).
- **Luciole** has its own [file manager settings](../../luciole/configuration.md).

## Noctalia tables

A table is the heading in square brackets above a group of settings. Replace `<name>` with your own name. For instance, a bar called `main` uses `[bar.main]`.

| Look up | Tables and keys |
| --- | --- |
| [Shell and shortcuts](shell.md) | Accessibility, language, clipboard history, keyboard shortcuts, storage |
| [Panels and launcher](panels.md) | Placement, search, Control Center, window switcher, on-screen indicators |
| [Wallpaper and colors](appearance.md) | Pictures, rotation, palettes, app templates |
| [Bars and dock](bars.md) | Placement, monitors, groups, widget actions |
| [Bar widget keys](bar-widgets.md) | Options by widget type, from active window to workspaces |
| [Desktop widget keys](desktop.md) | Position, size and options for each widget type |
| [Alerts and calendar](activity.md) | Notifications, filters, screenshots, accounts and reminders |
| [Devices and services](devices.md) | Sound, battery, Bluetooth, brightness, weather, system monitor |
| [Idle and lock screen](session.md) | Timers, power actions and the login box |
| [Plugins and automation](extensions.md) | Plugin sources, event hooks and scripting |

## Which file wins?

Noctalia starts with its built-in defaults and the system’s settings. It then reads the TOML files in `~/.config/noctalia/` in alphabetical order. You can start with one file called `config.toml`.

For example, to keep desktop sounds off without changing the volume of a music player, put this in your file.

```toml
[audio]
enable_sounds = false
```

If `[audio]` is already there, change the key under that heading. Noctalia reads choices saved by Settings in `~/.local/state/noctalia/settings.toml` last. If a value there overrides your file, [reset that option in Settings](../settings.md#undo-one-change).

## Check a change

Run `noctalia config validate` to check the settings together, or `noctalia config validate ./config.toml` to check one file. If only the combined result differs, check for a later file or a saved override.

See [Installation and startup](setup.md) for running Noctalia with a window manager.
