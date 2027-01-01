---
section: Umbriel
config: umbriel
order: 7
icon: keyboard
---

# Shortcuts and hot corners

Umbriel handles shortcuts that work across apps. For keys that only work in a panel, see [Pollen’s panel shortcuts](../pollen/shell.md#keybinds). Luciole has its own [file manager shortcuts](../luciole/shortcuts.md).

## `[keybinds]`

Write the key combination on the left and the action on the right. In a desktop session, `Mod` usually means **Super**. For example, to open the [workspace overview](../../overview.md) with **Super + O**, use this binding.

```toml
[keybinds]
"Mod+O" = "overview-toggle"
```

Umbriel uses its built-in shortcuts only when it has no configuration file. Once you have one, list every shortcut you want in `[keybinds]`. To drop a shortcut from an included file, set it to `"unbind"`.

To start a program, use `spawn` followed by its command. For example, `"Mod+E" = "spawn luciole"` opens Luciole.

### Shortcut options

Use a table instead of a string to set options. For example, this volume key also works on the lock screen:

```toml
[keybinds]
"XF86AudioRaiseVolume" = { action = "spawn pollen-msg volume-up", allow_when_locked = true }
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string |  | Action to run when you press the keys. Set this, `release` or both. |
| `allow_when_inhibited` | bool | `false` | Keep the shortcut working while an app has taken over compositor shortcuts. |
| `allow_when_locked` | bool | `false` | Keep the shortcut working on the lock screen. |
| `cooldown_ms` | int | `0` | Ignore the shortcut for this long after it runs, from 0 to 3600000 milliseconds. |
| `release` | string |  | Action to run when you let go. Needs a keyboard key or mouse button, not a wheel or a modifier alone. |
| `repeat` | bool | `true` | Repeat the action while you hold the keys. Modifier-only shortcuts and those with `submap` never repeat. |
| `submap` | string |  | Submap to enter after the action, or `reset` to leave one level. |

### Submaps

A submap is a set of shortcuts that works only while it is active. Start the key combination with `submap[<name>]` to put a shortcut in one.

```toml
[keybinds]
"Mod+S" = "submap resize"
"submap[resize],Left" = "window-modify-primary-extent -0.02"
"submap[resize],Right" = "window-modify-primary-extent +0.02"
"submap[resize],Escape" = "submap reset"
```

### Pollen Desktop commands

If you run Pollen Desktop, use `pollen-msg` for desktop actions such as opening the launcher. Run `pollen-msg --help` to list the commands.

```toml
[keybinds]
"Mod+Space" = "spawn pollen-msg panel-toggle launcher"
```

In Bash, Zsh or Fish, press **Tab** to complete `pollen-msg` commands, options and values. Plugin suggestions need a running desktop.

Use `pollen-msg <command> --help` for arguments and options. In a terminal, quote each argument that contains spaces. For example:

```sh
pollen-msg notification-show --urgency low "Backup finished" "Saved to My Drive"
pollen-msg screenshot-region --directory "My screenshots"
pollen-msg config-get theme.mode
pollen-msg config-set theme.mode "'light'"
```

`config-set` saves a persistent override, just like Settings. Its value is TOML, so the inner quotes around `light` are part of the value.

For scripts, `pollen-msg` prints strings as plain text and other results as JSON. Commands with no result print nothing. Errors go to standard error and return a nonzero exit status.

### Umbriel actions

To [switch windows](../../windows.md) on modifier release, bind the action directly.

```toml
[keybinds]
"Alt+Tab" = "window-switcher-hold"
"Alt+Shift+Tab" = "window-switcher-hold reverse"
```

`session-quit` asks for confirmation. Use `session-quit skip-confirmation` to end the session immediately. To open the overview with individual windows, use `overview-toggle spread`.

You can also bind a modifier on its own, a mouse button or the scroll wheel, such as `Mod+WheelUp`. If two entries use the same keys in the same submap, `umbriel config validate` warns you.

See [Umbriel actions](actions.md) for more commands. For startup commands, see [general settings](README.md#general).

## `[hot_corners.<corner>]`

A hot corner runs an action when you leave the pointer there. Set `delay_ms` to `0` to run it immediately. Replace `<corner>` with `top_left`, `top_right`, `bottom_left` or `bottom_right`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string |  | Action to run, such as `"overview-open"`. |
| `delay_ms` | int | `500` | How long the pointer must stay in the corner, from `0` to `10000` milliseconds. |
| `enabled` | bool | `false` | Turn this corner on or off. |

For example, to open the overview after half a second in the top left, use this table.

```toml
[hot_corners.top_left]
enabled = true
delay_ms = 500
action = "overview-open"
```

## `[hot_edges.<edge>]`

A hot edge runs an action when you keep pushing the pointer against the side of a screen. Replace `<edge>` with `left`, `right`, `top` or `bottom`. An edge shared with another display never triggers, and neither does any edge behind a focused fullscreen window.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string |  | Action to run, such as `"overview-open"`. |
| `enabled` | bool | `false` | Turn this edge on or off. |
| `overview` | bool | `false` | Also run the action while the overview is open. |
| `resistance_px` | int | `300` | How far you have to push past the edge, from 1 to 65535 pixels. |

```toml
[hot_edges.left]
enabled = true
action = "window-focus-left"
```
