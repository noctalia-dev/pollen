---
section: Pollen
config: pollen
order: 10
icon: book
label: Idle and session menu
---

# Idle actions and session menu

Pollen runs the idle timers. These settings apply to your session. To choose when to lock the screen and when to turn it off, see [Battery and sleep](../power.md).

## `[idle]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `behavior_order` | string array | `["lock", "screen-off", "lock-and-suspend"]` | Names of idle actions in order. |
| `pre_action_fade_seconds` | float | `2.0` | How long the screen fades before an idle action. |

## `[idle.behavior.<name>]`

`lock`, `screen-off` and `lock-and-suspend` are built in and start turned off. They run after 600, 660 and 900 seconds. Set only the keys you want to change. The defaults below are for `lock`.

For any other name, set `action` and `timeout`. It is on unless you set `enabled = false`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string | `"lock"` | Choose `lock`, `screen_off`, `suspend`, `lock_and_suspend` or `command`. |
| `command` | string | `""` | Command to run for a custom idle action. |
| `enabled` | bool | `false` | Enable or disable this behavior. |
| `lock_before_suspend` | bool | `true` | For `action = "suspend"`, lock the session first (equivalent to `action = "lock_and_suspend"`). |
| `locked_timeout` | float | `0.0` | Delay while locked. Set to zero to use `timeout`. |
| `resume_command` | string | `""` | Optional shell command to run when activity resumes. |
| `timeout` | float | `600.0` | Seconds of inactivity before the action runs. Fractions are allowed. |

## `[shell.session]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `grid` | bool | `false` | Show the session actions in a grid. |
| `grid_columns` | int | `3` | Actions per row when `grid` is `true` (`1` to `5`). |
| `show_shortcuts` | bool | `true` | Show each action's keyboard shortcut. Hidden shortcuts still work. |

## `[[shell.session.actions]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string | `"lock"` | `lock`, `logout`, `suspend`, `lock_and_suspend`, `reboot`, `reboot_uefi`, `shutdown` or `command` (custom entry). |
| `command` | string | `""` | Run with `/bin/sh -c` instead of the built-in handler. |
| `countdown_seconds` | float | `0.0` | Delay the action by this many seconds. Choose the action again to run it immediately. Press **Esc** or move to another action with the arrow keys to stop the countdown. |
| `enabled` | bool | `true` | `false` hides the button. |
| `glyph` | string | `""` | Bar-style icon id. |
| `label` | string | `""` | Button label (otherwise translated defaults). |
| `shortcut` | string | `"1"` | Key or key combination that runs the action in the open menu. |
| `variant` | enum | `"default"` | Appearance of the button. |

## `[lockscreen]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `lock_before_suspend` | bool | `true` | Lock on logind `PrepareForSleep` before suspend, hibernate or lid-close sleep. |
