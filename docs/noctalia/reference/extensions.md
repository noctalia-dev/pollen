---
section: Reference
order: 11
icon: book
label: Plugins and automation
---

# Plugins and automation

To use a plugin, start with [Add a plugin](../plugins.md). This page covers plugin sources and commands that run when an event occurs.

## `[plugins]`

To add a local plugin folder, open **Settings → Plugins → Add source**. You can update a Git source from its row. Noctalia leaves local folders alone.

| Key | What it controls |
| --- | --- |
| `auto_update` | Update `all`, `official` or `none` of the Git sources automatically. |
| `enabled` | Plugin IDs to activate. |

## `[[plugins.source]]`

| Key | What it controls |
| --- | --- |
| `enabled` | Make this source available. |
| `kind` | Use `git` for a repository or `path` for a local folder. |
| `location` | Repository address or local folder. |
| `name` | Unique source name. |

## `[plugin_settings."<author>/<plugin>"]`

| Key | What it controls |
| --- | --- |
| `<setting>` | A setting declared by the plugin for all its entries. |

## `[hooks]`

Each key names an event. Its value is the command to run. See [hook commands](https://docs.noctalia.dev/noctalia/automation/hooks/) for the variables available to each event.

| Key | When it runs |
| --- | --- |
| `battery_charging` | When the battery enters charging after the previous tracked battery hook state was not charging. |
| `battery_discharging` | When the battery enters discharging after the previous tracked battery hook state was not discharging. |
| `battery_percentage_changed` | When the normalized whole battery percentage changes. |
| `battery_plugged` | When the battery enters fully charged or pending charge after the previous tracked battery hook state was not plugged. |
| `bluetooth_disabled` | Bluetooth turns off. |
| `bluetooth_enabled` | Bluetooth turns on. |
| `colors_changed` | After the theme palette is resolved and terminal templates are updated. |
| `logging_out` | Immediately before the session panel runs the logout sequence. |
| `power_profile_changed` | When the active UPower power profile changes (for example `performance`, `balanced`, or `power-saver`). |
| `rebooting` | Immediately before the session panel runs reboot or reboot to UEFI. |
| `session_locked` | When the compositor confirms the session lock. |
| `session_unlocked` | When the session leaves the locked state. |
| `shutting_down` | Immediately before the session panel runs shutdown. |
| `started` | Once after Noctalia finishes startup (IPC ready). |
| `theme_mode_changed` | When the active theme switches between light and dark. |
| `wallpaper_changed` | After a persisted wallpaper path change is applied. |
| `wifi_disabled` | Wi-Fi turns off. |
| `wifi_enabled` | Wi-Fi turns on. |

## Write a plugin

A plugin has a manifest called `plugin.toml` and one or more Luau scripts. Each entry describes where its script runs. A desktop widget publishes its controls in `update()`, while a launcher entry responds to searches.

- [Build a plugin](https://docs.noctalia.dev/noctalia/plugins/development/)
- [Choose an entry type](https://docs.noctalia.dev/noctalia/plugins/development/entries/)
- [Look up the plugin API](https://docs.noctalia.dev/noctalia/plugins/development/plugin-api/)
- [Control Noctalia from scripts](https://docs.noctalia.dev/noctalia/ipc/)
