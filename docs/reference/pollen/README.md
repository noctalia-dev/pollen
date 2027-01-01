---
section: Pollen Desktop
config: pollen
order: 1
icon: book
label: Configuration
---

# Pollen Desktop configuration

Pollen Desktop runs the bars, panels, wallpaper and notifications. Write its settings in `~/.config/pollen/config.toml`. Other components have [their own files](../README.md).

## Check and export your settings

Run `pollen-desktop --version` (or `-v` or `-V`) to see the installed version and Git revision, when available. A `-dirty` suffix means the build included uncommitted changes.

Run `pollen-desktop config validate` to check the desktop configuration, including saved Settings changes. To check one file on its own without loading its includes or other files, run `pollen-desktop config validate path/to/file.toml`.

Warnings do not stop the desktop from loading. The summary counts them, and each warning on standard error identifies the setting and its location when available.

To see what the desktop would load from disk, including defaults, run:

```sh
pollen-desktop config export > ~/pollen-effective.toml
```

Both commands work without a running desktop. Warnings go to stderr. Errors return a nonzero status and prevent TOML output. Save the export outside `~/.config/pollen/` so Pollen won’t load it as another config file. Check for private values before sharing it.

## Pollen tables

A table is the heading in square brackets above a group of settings. Replace `<name>` with your own name. For instance, a bar called `main` uses `[bar.main]`.

| Look up | Tables and keys |
| --- | --- |
| [General](shell.md) | Accessibility, language, clipboard history, keyboard shortcuts, storage |
| [Panels and launcher](panels.md) | Placement, search, Control Center, window switcher, on-screen indicators |
| [Wallpaper and theme](appearance.md) | Pictures, rotation, palettes, app templates |
| [Bars](bars.md) | Placement, monitors, groups, widget actions |
| [Bar widgets](bar-widgets.md) | [Dock](bar-widgets.md#widget-dock), clock, workspaces and other widgets |
| [Desktop icons and widgets](desktop.md) | Icon size, preferred display and widget layout |
| [Notifications, capture and calendar](activity.md) | Notifications, filters, screenshots, accounts and reminders |
| [Devices and services](devices.md) | Sound, battery, Bluetooth, brightness, weather, system monitor |
| [Idle, session menu and lock screen](session.md) | Timers, locking and power actions |
| [Plugins and hooks](extensions.md) | Plugin sources, event hooks and scripting |

To control the running desktop from a script or shortcut, see [Commands](commands.md).

## Which file wins?

You can split your desktop settings across TOML files in `~/.config/pollen/`. Pollen reads them in alphabetical order. If a key appears in several files, the last value wins.

For example, to turn off desktop sounds while leaving your music player alone, put this in `config.toml`.

```toml
[audio]
enable_sounds = false
```

If `[audio]` is already there, change the key under that heading. Settings saves its own changes in `~/.local/state/pollen/pollen.toml`. Those values take priority. To use your file again, [reset the page in Settings](../../settings.md#undo-your-changes) or remove the key from that file.
