---
section: Umbriel
config: umbriel
order: 7
icon: keyboard
label: Shortcuts and corners
---

# Global shortcuts and hot corners

Umbriel handles shortcuts that work across apps. For keys that only work in a panel, see [Pollen’s panel shortcuts](shell.md#keybinds). Luciole has its own [file manager shortcuts](luciole-shortcuts.md).

## `[keybinds]`

Write the key combination on the left and the action on the right. In a desktop session, `Mod` usually means **Super**. For example, to open the [workspace overview](../overview.md) with **Super + O**, use this binding.

```toml
[keybinds]
"Mod+O" = "overview-toggle"
```

To start a program, use `spawn` followed by its command. For example, `"Mod+E" = "spawn luciole"` opens Luciole.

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

To see individual windows across workspaces, choose **Toggle overview** in the shortcut editor and turn on **Use spread overview** (`overview-toggle spread`). The same switch is available for **Open overview** (`overview-open spread`).

To [switch windows](../windows.md) on modifier release, bind the action directly.

```toml
[keybinds]
"Alt+Tab" = "window-switcher-hold"
"Alt+Shift+Tab" = "window-switcher-hold reverse"
```

**Log out** asks for confirmation by default. Turn off **Ask before logging out** only if you want the shortcut to end your session immediately (`session-quit skip-confirmation`).

When Umbriel starts [with an overrides file](configuration.md), **Keyboard shortcuts → Global** shows inherited shortcuts and saved edits. Editing a shortcut saves only that binding in the overrides file. Removing or moving an inherited shortcut writes `"unbind"` for the original chord so it stops firing without modifying `config.toml`. Select the reset arrow beside a shortcut to remove its override, or the one beside the page name to restore all inherited global shortcuts.

If the keys you record are already in use in the same submap, Settings warns you and keeps your previous choice. You can use the same keys in another submap.

To bind a modifier tap, mouse button or scroll wheel, select the pencil button beside **Shortcut** and type it, for example `Mod+WheelUp`. Under **Advanced**, you can type commands instead of choosing actions, set a cooldown, choose a submap or allow the shortcut on the lock screen.

Changing `Mod` can make two shortcuts use the same keys. For example, with `Mod` set to **Shift**, both `Mod+Space` and `Mod+Shift+Space` use **Shift + Space**. Settings keeps both bindings and marks the overlap in **Keyboard shortcuts**.

See [Umbriel actions](actions.md) for more commands. For startup commands, see [general settings](configuration.md#general).

## `[hot_corners.<corner>]`

A hot corner runs an action when you leave the pointer there. Replace `<corner>` with `top_left`, `top_right`, `bottom_left` or `bottom_right`.

In Settings, open **Gestures & Hot Corners** to choose an action and delay for each corner. Set the delay to `0` to run the action immediately. For an action outside the list, enter a custom one such as `screenshot-region` or `spawn pollen-msg color-pick`.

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
