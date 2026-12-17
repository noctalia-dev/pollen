---
section: Pollen
config: pollen
order: 11
icon: book
label: Plugins and automation
---

# Plugins and automation

To use a plugin, start with [Add a plugin](../plugins.md). This page covers plugin sources and commands that run when an event occurs.

## `[plugins]`

To add a local plugin folder, open **Settings → Plugins → Add source**. You can update a Git source from its row. Local folders stay as you left them.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `auto_update` | enum | `"all"` | Update `all`, `official` or `none` of the Git sources automatically. |
| `enabled` | string array | `[]` | Plugin IDs to activate. |

## `[[plugins.source]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | Make this source available. |
| `kind` | enum | `"git"` | Use `git` for a repository or `path` for a local folder. |
| `location` | string | `"https://github.com/noctalia-dev/official-plugins"` | Repository address or local folder. |
| `name` | string | `"official"` | Unique source name. |

## `[plugin_settings."<author>/<plugin>"]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `<setting>` | string |  | A setting declared by the plugin for all its entries. |

## `[hooks]`

Each key names an event. Its value is the command to run.

| Key | Type | Default | When it runs |
| --- | --- | --- | --- |
| `battery_charging` | string array | `[]` | When the battery enters charging after the previous tracked battery hook state was not charging. |
| `battery_discharging` | string array | `[]` | When the battery enters discharging after the previous tracked battery hook state was not discharging. |
| `battery_percentage_changed` | string array | `[]` | When the normalized whole battery percentage changes. |
| `battery_plugged` | string array | `[]` | When the battery enters fully charged or pending charge after the previous tracked battery hook state was not plugged. |
| `bluetooth_disabled` | string array | `[]` | Bluetooth turns off. |
| `bluetooth_enabled` | string array | `[]` | Bluetooth turns on. |
| `colors_changed` | string array | `[]` | After the theme palette is resolved and terminal templates are updated. |
| `logging_out` | string array | `[]` | Immediately before the session panel runs the logout sequence. |
| `power_profile_changed` | string array | `[]` | When the active UPower power profile changes (for example `performance`, `balanced`, or `power-saver`). |
| `rebooting` | string array | `[]` | Immediately before the session panel runs reboot or reboot to UEFI. |
| `session_locked` | string array | `[]` | When the compositor confirms the session lock. |
| `session_unlocked` | string array | `[]` | When the session leaves the locked state. |
| `shutting_down` | string array | `[]` | Immediately before the session panel runs shutdown. |
| `started` | string array | `[]` | When the desktop is ready to accept commands. |
| `theme_mode_changed` | string array | `[]` | When the active theme switches between light and dark. |
| `wallpaper_changed` | string array | `[]` | After a persisted wallpaper path change is applied. |
| `wifi_disabled` | string array | `[]` | Wi-Fi turns off. |
| `wifi_enabled` | string array | `[]` | Wi-Fi turns on. |
