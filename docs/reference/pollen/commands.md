---
section: Pollen Desktop
order: 12
icon: keyboard
label: Commands
---

# Pollen Desktop commands

Use `pollen-msg` to control the running desktop from a script, a terminal or a [global shortcut](../umbriel/shortcuts.md#keybinds). To check or export your settings without a running desktop, use [`pollen-desktop`](#pollen-desktop). For windows and workspaces, see [Umbriel’s actions](../umbriel/actions.md).

## Run a command

In a terminal, put the command after `pollen-msg`. Quote any argument that contains spaces.

```sh
pollen-msg panel-toggle launcher
```

In a shortcut, add `spawn` in front. In a [bar widget’s actions](bars.md#widget-name-actions), leave out `pollen-msg`.

```toml
[keybinds]
"Mod+V" = "spawn pollen-msg panel-toggle clipboard"
```

Run `pollen-msg --help` to list the commands in your version, or `pollen-msg <command> --help` for one command’s options. In Bash, Zsh or Fish, press **Tab** to complete commands, options and values. Plugin suggestions need a running desktop.

For scripts, `pollen-msg` prints strings as plain text and other results as JSON. Commands with no result print nothing. Errors go to standard error and return a nonzero exit status.

In the tables, `<name>` is required and `[name]` is optional.

### Values

Write volume and brightness as a percentage, such as `65` or `65%`, or as a fraction with a decimal point, such as `0.65`.

### Displays

Name a display by its connector, such as `DP-1`, or by a whole word from its description, make, model or serial number. Run `umbriel outputs` to see them.

## Panels and launcher

| Panel | ID | Context |
| --- | --- | --- |
| Launcher | `launcher` | Text to search for, such as `/win` |
| Control Center | `control-center` | `home`, `media`, `audio`, `monitor`, `system`, `power`, `network`, `bluetooth`, `weather`, `calendar` or `notifications` |
| Clipboard | `clipboard` |  |
| Session menu | `session` |  |
| Wallpaper picker | `wallpaper` |  |
| Workspace layout | `workspace-layout` |  |
| Hidden tray icons | `tray-drawer` |  |

| Command | What it does |
| --- | --- |
| `dmenu [options]` | Pick a line from stdin in the launcher |
| `panel-close [id]` | Close the active panel, or close the named panel if it is active |
| `panel-open <id> [context...]` | Open a panel with optional context |
| `panel-toggle <id> [context...]` | Toggle a panel by id, optionally with context (e.g. launcher /emo, control-center audio) |

`dmenu` reads one item per line from standard input and prints the one you pick. It exits with status 1 if you cancel. Use `-p` or `--prompt` to set the prompt.

```sh
printf 'Lock\nLogout\nReboot' | pollen-msg dmenu -p Session
```

## Settings and configuration

Name a page to open Settings there, for example `pollen-msg settings-open displays`. Other pages include `appearance`, `bars`, `wallpaper`, `notifications`, `keybinds`, `sound`, `network`, `bluetooth`, `power`, `accessibility` and `plugins`.

`config-set` saves a lasting override, just like Settings. Its value is TOML, so a string needs its own quotes inside the shell’s:

```sh
pollen-msg config-get theme.mode
pollen-msg config-set theme.mode "'light'"
```

| Command | What it does |
| --- | --- |
| `config-get <path>` | Get a config value |
| `config-reload` | Reload the config file |
| `config-set <path> <value>` | Save a persistent config override |
| `log-level-get` | Print the current console log level |
| `log-level-set <level>` | Set the console log level. Use `debug`, `info`, `warn` or `error` |
| `settings-close` | Close the settings window |
| `settings-open [context...]` | Open the settings window, or focus it if already open, optionally at a specific section |
| `settings-open-plugin <plugin-id>` | Open the settings window at a plugin's settings |
| `settings-open-widget [bar-name] [widget-name]` | Open the settings window at a bar widget. Give both names, or neither in a widget’s action to open that widget |
| `settings-toggle [context...]` | Toggle the settings window, optionally at a specific section |
| `status` | Print current state as JSON |

## Bars

Name a bar, a [display](#displays), or both. Leave both out to change every bar. These changes are temporary. To keep one, [edit the bar](bars.md#bar-name).

`dock-cycle` works only as a [dock widget’s action](bars.md#widget-name-actions).

| Command | What it does |
| --- | --- |
| `bar-auto-hide-set <state> [bar-name] [monitor-selector]` | Set auto-hide state for a bar. Use `off`, `on` or `smart` |
| `bar-hide [bar-name] [monitor-selector]` | Hide one or all bars and release their layout gaps |
| `bar-layer-set <layer> [bar-name] [monitor-selector]` | Set one or all bar layers. Use `top`, `overlay` or `auto` |
| `bar-reserve-toggle [bar-name] [monitor-selector]` | Temporarily toggle reserve space for one or all bars |
| `bar-show [bar-name] [monitor-selector]` | Show one or all bars |
| `bar-toggle [bar-name] [monitor-selector]` | Toggle visibility for one or all bars |
| `dock-cycle <direction>` | Step to the adjacent running item or workspace in the invoking Dock. Use `next` or `previous` |

## Volume and microphone

The step is 5% unless you give one. Volume stops at 100% unless you allow [higher volume](devices.md#audio).

| Command | What it does |
| --- | --- |
| `effects-profile-set <kind> <profile>` | Set the EasyEffects output or input profile. Use `output` or `input`, then the profile |
| `mic-mute-toggle` | Toggle microphone mute |
| `mic-volume-down [step]` | Decrease microphone volume |
| `mic-volume-osd [value]` | Show the microphone volume OSD without changing volume (defaults to the current volume) |
| `mic-volume-set <value>` | Set microphone volume |
| `mic-volume-up [step]` | Increase microphone volume |
| `volume-down [step]` | Decrease speaker volume |
| `volume-mute-toggle` | Toggle speaker mute |
| `volume-osd [value]` | Show the volume OSD without changing volume (defaults to the current volume) |
| `volume-set <value>` | Set speaker volume |
| `volume-up [step]` | Increase speaker volume |

## Media players

These control the active player. The volume step is 5% unless you give one.

| Command | What it does |
| --- | --- |
| `media-next` | Skip to the next track |
| `media-next-player` | Make the next media player active |
| `media-pause` | Pause playback |
| `media-play` | Resume playback |
| `media-previous` | Go to the previous track |
| `media-previous-player` | Make the previous media player active |
| `media-stop` | Stop playback |
| `media-toggle` | Play or pause |
| `media-volume-down [step]` | Decrease the active player's volume |
| `media-volume-set <value>` | Set the active player's volume |
| `media-volume-up [step]` | Increase the active player's volume |

## Screenshots and annotation

| Command | What it does |
| --- | --- |
| `annotate [path...] [options]` | Draw on the screen over running apps, or annotate an image file; press **Z** or the Freeze button to capture the background |
| `color-pick` | Pick a color from the screen and copy its hex value |
| `screenshot-all [options]` | Capture all monitors in one image |
| `screenshot-annotate [options]` | Freeze the screen and annotate it, then copy or save |
| `screenshot-output [output...] [options]` | Capture the focused or named monitor |
| `screenshot-region [options]` | Start an interactive region screenshot |
| `screenshot-window [options]` | Capture the focused window |

Every command here except `color-pick` accepts these options, which override your [screenshot settings](activity.md#shell-screenshot) once. Each switch has a `--no-` form, such as `--no-freeze-screen`.

| Option | What it does |
| --- | --- |
| `--annotate` | Open the editor before saving or copying |
| `--append-mode-suffix` | Add the kind of capture to the filename |
| `--confirm-region` | Wait for confirmation after you select a region |
| `--copy-to-clipboard` | Copy the picture |
| `--directory <dir>` | Save in this folder, starting from the current one |
| `--filename-pattern <pattern>` | Name the file |
| `--format <format>` | Choose the image format |
| `--freeze-screen` | Freeze the screen first |
| `--pipe-command <command>` | Choose the command for `--pipe-to-command` |
| `--pipe-to-command` | Send the picture to a command |
| `--quality <1-100>` | Set the image quality |
| `--remember-last-region` | Start with your last selection |
| `--save-to-file` | Save the picture |
| `--show-cursor` | Include the pointer |
| `--skip-annotate-on-copy-save` | Skip the editor when you press **Ctrl + C** or **Ctrl + S** |

`screenshot-output` also accepts `--pick` to click the display you want.

## Screen recording and replay

| Command | What it does |
| --- | --- |
| `recording-pause` | Pause the current screen recording |
| `recording-pause-toggle` | Pause or resume the current screen recording |
| `recording-resume` | Resume a paused screen recording |
| `recording-start` | Choose what to record with the desktop portal |
| `recording-status` | Show the recording state, elapsed time and last saved file |
| `recording-stop` | Save the screen recording or cancel source selection |
| `recording-toggle` | Start or stop a screen recording |
| `replay-save` | Save a clip and keep buffering |
| `replay-start` | Choose a source and start Instant Replay |
| `replay-stop` | Stop Instant Replay without saving another clip |
| `replay-toggle` | Start or stop Instant Replay |

## Brightness and night light

For `brightness-set`, `brightness-up` and `brightness-down`, the target can be `current`, `all` or a [display](#displays). The step is 5% unless you give one. Keyboard backlight values are whole percentages from 0 to 100. Night light temperatures go from 2000 to 7500 K.

| Command | What it does |
| --- | --- |
| `brightness-down [target] [step]` | Decrease brightness (defaults to current monitor) |
| `brightness-list-backlight-devices` | List available sysfs backlight device names |
| `brightness-osd <value>` | Show brightness OSD without changing brightness |
| `brightness-set [target] <value>` | Set brightness (defaults to current monitor) |
| `brightness-up [target] [step]` | Increase brightness (defaults to current monitor) |
| `keyboard-backlight-down` | Decrease all keyboard backlights by 5% |
| `keyboard-backlight-osd <value>` | Show keyboard backlight OSD without changing brightness |
| `keyboard-backlight-set <value>` | Set all keyboard backlights (0-100 percentage) |
| `keyboard-backlight-toggle` | Toggle all keyboard backlights on/off |
| `keyboard-backlight-up` | Increase all keyboard backlights by 5% |
| `nightlight-disable` | Disable night light schedule |
| `nightlight-enable` | Enable night light schedule |
| `nightlight-force-toggle` | Toggle forced night light mode |
| `nightlight-temperature-clear` | Return night light to its scheduled or forced temperature |
| `nightlight-temperature-set <kelvin>` | Override the night light temperature |
| `nightlight-toggle` | Toggle night light schedule |

## Wallpaper and theme

For one display, use its connector name, such as `DP-1`. Leave it out to change them all.

| Command | What it does |
| --- | --- |
| `color-scheme-get` | Print the active color scheme source and name as JSON |
| `color-scheme-set <source> <name>` | Save the palette source and selection |
| `templates-apply` | Apply configured theme templates for the current palette |
| `theme-mode-get` | Print the current resolved theme mode |
| `theme-mode-set <mode>` | Save the theme mode |
| `theme-mode-toggle` | Toggle theme mode between dark and light |
| `wallpaper-get [connector]` | Print default wallpaper path, or effective path for an output |
| `wallpaper-next [connector]` | Switch to the next wallpaper immediately |
| `wallpaper-previous [connector]` | Switch to the previous wallpaper immediately |
| `wallpaper-random [connector]` | Switch to a random wallpaper immediately |
| `wallpaper-set [connector] <path>` | Set wallpaper for all or a specific output (persisted) |

`theme-mode-set` accepts `dark`, `light` or `auto`. For `color-scheme-set`, give a source and a name:

```sh
pollen-msg color-scheme-set builtin Nord
pollen-msg color-scheme-set wallpaper m3-content
pollen-msg color-scheme-set community Oxocarbon
pollen-msg color-scheme-set custom my-palette
```

## Notifications and on-screen display

| Command | What it does |
| --- | --- |
| `notification-clear-active` | Dismiss all currently active notifications |
| `notification-clear-history` | Clear notification history |
| `notification-dnd-get` | Print notification Do Not Disturb state |
| `notification-dnd-set <state>` | Set notification Do Not Disturb state. Use `on` or `off` |
| `notification-dnd-toggle` | Toggle notification Do Not Disturb state |
| `notification-invoke-latest` | Invoke the default action of the most recent active notification |
| `notification-show <summary> [body...] [options]` | Show a desktop notification |
| `osd-disable` | Disable OSD popups |
| `osd-enable` | Enable OSD popups |
| `osd-show <icon> [value...]` | Show a custom OSD popup |
| `osd-toggle` | Toggle OSD popups |

`notification-show` accepts these options. Put `--` before text that starts with a dash.

| Option | What it does |
| --- | --- |
| `--app-name <name>` | Application name |
| `--category <category>` | Notification category |
| `--desktop-entry <id>` | Desktop entry ID |
| `--icon <icon>` | Icon |
| `--timeout-ms <ms>` | How long to show it, in milliseconds |
| `--urgency <level>` | `low`, `normal` or `critical` |

```sh
pollen-msg notification-show --urgency low "Backup finished" "Saved to My Drive"
```

For a progress bar, give `osd-show` a JSON object with `icon`, `value`, `progress` and `inactive`. Only `icon` is required.

## Network and Bluetooth

| Command | What it does |
| --- | --- |
| `bluetooth-disable` | Disable Bluetooth |
| `bluetooth-enable` | Enable Bluetooth |
| `bluetooth-get` | Print Bluetooth state |
| `bluetooth-toggle` | Toggle Bluetooth |
| `network-toggle` | Disconnect the active network, or reconnect when nothing is connected |
| `wifi-disable` | Disable Wi-Fi |
| `wifi-enable` | Enable Wi-Fi |
| `wifi-get` | Print Wi-Fi state |
| `wifi-toggle` | Toggle Wi-Fi |

## Session and power

To lock the screen or sign out, use [Umbriel’s actions](../umbriel/actions.md#system).

| Command | What it does |
| --- | --- |
| `caffeine-disable` | Disable caffeine (idle inhibitor) |
| `caffeine-enable` | Enable caffeine (idle inhibitor) |
| `caffeine-toggle` | Toggle caffeine (idle inhibitor) |
| `power-cycle [direction]` | Step through UPower's ordered profile list, forward by default (wraps). Use `next` or `previous` |
| `power-set <profile>` | Set the UPower power profile (e.g. performance, balanced, power-saver) |
| `session-reboot` | Reboot the computer |
| `session-shutdown` | Shut down the computer |
| `session-suspend` | Suspend the computer |

## Workspaces and keyboard layout

| Command | What it does |
| --- | --- |
| `keyboard-layout-next` | Switch to the next keyboard layout |
| `workspace-cycle <direction>` | Switch to the adjacent workspace on the target monitor (stops at both ends). Use `next` or `previous` |
| `workspace-layout-cycle <direction>` | Cycle the focused workspace layout. Use `next` or `previous` |

## Clipboard

| Command | What it does |
| --- | --- |
| `clipboard-clear` | Clear clipboard history |
| `clipboard-copy <text>` | Copy text to the clipboard |
| `clipboard-get` | Print the most recent clipboard text (empty when the selection holds no text) |

## Desktop widgets

| Command | What it does |
| --- | --- |
| `desktop-widgets-edit-close` | Save changes and close Edit Mode |
| `desktop-widgets-edit-open [control-center]` | Open Edit Mode, optionally on [Control Center](../../controls.md#customize-home) |
| `desktop-widgets-edit-toggle` | Toggle Edit Mode |
| `desktop-widgets-hide` | Hide desktop widgets now (runtime only; does not change the saved setting) |
| `desktop-widgets-show` | Show desktop widgets now (runtime only; does not change the saved setting) |
| `desktop-widgets-toggle` | Toggle desktop widgets visibility (runtime only; does not change the saved setting) |

## Plugins

The target of `plugin-dispatch` is `focused`, `all` or a [display](#displays). Add `:` and a bar name to reach one bar.

| Command | What it does |
| --- | --- |
| `plugin-disable <author/plugin>` | Disable a plugin |
| `plugin-dispatch <author/plugin:entry> <target[:bar-name]> <event> [payload]` | Dispatch an event to a plugin entry |
| `plugin-enable <author/plugin>` | Enable a plugin |
| `plugin-list` | List installed plugins |
| `plugin-source-add <name> <kind> <location>` | Add a plugin source. The kind is `git` or `path` |
| `plugin-source-list` | List plugin sources |
| `plugin-source-remove <name>` | Remove a plugin source |
| `plugin-source-update <name>` | Update the plugins from a source |

## pollen-desktop

`pollen-desktop` is the desktop itself. Without arguments, it starts the desktop. The commands below print their result and exit, whether or not the desktop is running.

| Command | What it does |
| --- | --- |
| `pollen-desktop config export` | Print the effective desktop configuration as TOML |
| `pollen-desktop config validate [file]` | Check the desktop configuration, including saved Settings changes, or only the given file |
| `pollen-desktop --help` | List the commands. Also `-h` |
| `pollen-desktop --version` | Show the installed version. Also `-v` or `-V` |

See [Check and export your settings](README.md#check-and-export-your-settings) for warnings, errors and where to save an export.
