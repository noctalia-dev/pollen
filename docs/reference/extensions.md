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

Open **Settings → Plugins → Sources & Updates → Add source** and give the source a unique name.

- For **Git repository**, enter the HTTPS URL. The repository needs a `catalog.toml` at the root.
- For **Local folder**, type the path or use the folder button to choose the directory containing your plugins. Pollen does not update local folders.

Check the plugin IDs before adding a source. A later source can override a plugin you already have enabled. Only add sources you trust.

Turn a source off to keep its downloads for later. Removing a custom source deletes its managed downloads, not your local folders or plugin preferences. You can turn off the official source but cannot remove it.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `auto_update` | enum | `"all"` | Update `all`, `official` or `none` of the Git sources automatically. |
| `enabled` | string array | `[]` | Plugin IDs to activate. |

## `[[plugins.source]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | Make this source available. |
| `kind` | enum | `"git"` | Use `git` for a repository or `path` for a local folder. |
| `location` | string | `"https://github.com/noctalia-dev/pollen-plugins"` | Repository address or local folder. |
| `name` | string | `"official"` | Unique source name. |

## `[plugin_settings."<author>/<plugin>"]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `<setting>` | string |  | A setting declared by the plugin for all its entries or for one of its panels. |

## Widget settings

In `plugin.toml`, use `[[widget.setting]]` for a choice each copy of a widget can make independently. Use a top-level `[[setting]]` instead for a choice shared by the whole plugin.

```toml
[[widget]]
id = "exchange"
entry = "exchange.luau"
capabilities = { icon = false }

[[widget.setting]]
key = "currency"
type = "string"
default = "EUR"
label_key = "settings.currency"
section = "essential"

[[widget.setting]]
key = "decimals"
type = "int"
default = 2
min = 0
max = 6
label_key = "settings.decimals"
section = "settings.formatting"
```

Use `essential` for the few choices people need first. Use `content` (the default), `behavior`, `appearance` or `actions` for the other controls, or give a translation key for a section of your own. Add the labels and custom section titles to the plugin’s translations. Controls follow declaration order within each section.

For a desktop widget, put `[[desktop_widget.setting]]` under its `[[desktop_widget]]` entry. Use the same `section` values as for bar widgets. The desktop editor adds placement and background controls.

For bar widgets, the `text`, `icon` and `actions` capabilities default to `true`. Turn off controls your widget does not support. Leave shared settings such as `enabled`, `font`, `background` and `actions` to the bar.

## Control Center controls

A plugin can offer several controls in the [Home layout editor](../controls.md#customize-home). Give each one a unique ID in `plugin.toml`. For example, this card adds a counter with a button:

```toml
[[control]]
id = "counter"
entry = "counter.luau"
presentation = "card"
```

In `counter.luau`, use `control.render` to put labels, buttons, sliders or other `ui` elements in the card. Home sets the width and the contents determine the height.

```lua
local count = 0

function update()
    control.render(ui.column({gap = 8}, {
        ui.label({text = "Count " .. tostring(count)}),
        ui.button({key = "inc", text = "Increment", onClick = "increment"})
    }))
end

function increment()
    count += 1
    update()
end
```

For a single action or toggle, use `presentation = "tile"` (the default). Set the name with `control.setLabel("Record")` and the icon with `control.setIcon("video")`. Handle clicks in `onClick()` and right-clicks in `onRightClick()`. Call `control.setActive(true)` or `control.setActive(false)` to show a toggle state. Use `control.setEnabled(false)` to disable the tile.

If you previously offered `[[shortcut]]`, change it to `[[control]]` and replace `shortcut.` with `control.` in the script.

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
