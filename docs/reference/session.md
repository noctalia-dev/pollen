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
| `locked_timeout` | float | `0.0` | Seconds of inactivity while locked. Set to zero to use `timeout`. |
| `resume_command` | string | `""` | Optional shell command to run when activity resumes. |
| `timeout` | float | `600.0` | Seconds of inactivity before the action runs, up to 14400 (four hours). Fractions are allowed. Zero never runs it. |

When Umbriel confirms a lock, waiting timers use `locked_timeout`. Unlocking restores `timeout`. Actions that have already run don’t run again just because the lock state changed. The [hooks](extensions.md#hooks) `session_locked` and `session_unlocked` run on the corresponding changes, not when Desktop starts or requests a lock.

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
| `lock_before_suspend` | bool | `true` | Lock before **Suspend** and when logind announces sleep, including hibernation and lid-close sleep. |

## Which requests lock first?

| Request | Lock policy |
| --- | --- |
| **Suspend** in the menu or launcher, `pollen-msg session-suspend` | Follow `[lockscreen] lock_before_suspend`. |
| **Lock & Suspend** or idle `action = "lock_and_suspend"` | Always require a confirmed lock. |
| Idle `action = "suspend"` | Follow only that rule’s `lock_before_suspend`, which defaults to `true`. Set it to `false` to suspend without locking. |
| System sleep announced by logind | Follow `[lockscreen] lock_before_suspend`, except for the first sleep signal within five seconds of an opted-out idle suspend. |

If a lock and a suspend come due together, Pollen locks first. A custom session `command` replaces the built-in action and is responsible for its own lock policy. logind doesn’t identify who requested sleep, so an unrelated sleep signal in the opt-out window can also use the exception.

`umbriel msg session-lock` requests a lock. A successful command means the request was accepted, not that every screen is covered. For a built-in suspend that requires locking, Pollen waits up to five seconds for Umbriel to confirm coverage. Failure cancels the suspend, even if the lock completes later.

For system sleep, Pollen can only delay logind, up to its configured limit or five seconds, whichever is shorter. If the lock wasn’t confirmed in time, Pollen warns you on wake. Without logind, manual locks and Pollen’s own suspend checks still work.
