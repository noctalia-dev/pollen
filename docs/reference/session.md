---
section: Pollen
config: pollen
order: 10
icon: book
label: Idle and lock screen
---

# Idle actions, session menu and lock screen

Pollen runs the idle timers. The greeter displays the lock screen. These settings apply to your session. To choose when to lock the screen and when to turn it off, see [Battery and sleep](../power.md).

## `[idle]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `behavior_order` | string array | `["lock", "screen-off", "lock-and-suspend"]` | Names of idle actions in order. |
| `pre_action_fade_seconds` | float | `2.0` | How long the screen fades before an idle action. |

## `[idle.behavior.<name>]`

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
| `show_shortcuts` | bool | `true` | Show each action's keyboard shortcut at its top right corner. |

## `[[shell.session.actions]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `action` | string | `"lock"` | `lock`, `logout`, `suspend`, `lock_and_suspend`, `reboot`, `reboot_uefi`, `shutdown` or `command` (custom entry). |
| `command` | string | `""` | Run with `/bin/sh -c` instead of the built-in handler. |
| `countdown_seconds` | float | `0.0` | First activation starts a countdown on the button. Activate again to run now. Escape or moving to another entry cancels. |
| `enabled` | bool | `true` | `false` hides the button. |
| `glyph` | string | `""` | Bar-style icon id. |
| `label` | string | `""` | Button label (otherwise translated defaults). |
| `lockscreen_shortcut` | string | `""` | Key that triggers the action from the lock screen. |
| `shortcut` | string | `"1"` | Key or key combination that runs the action in the open menu. |
| `variant` | enum | `"default"` | Appearance of the button. |

## `[lockscreen]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `allow_empty_password` | bool | `false` | Let Enter submit an empty password (some security-key PAM stacks). |
| `blur_intensity` | float | `0.5` | Background blur (`0.0` to `1.0`). |
| `blurred_desktop` | bool | `false` | Capture each output before locking and use it as the background. |
| `dnd` | bool | `false` | Enable Do Not Disturb while locked and restore it on unlock. |
| `edge_smoothness` | float | `0.3` | Feathering at transition edges (`0.0` to `1.0`). |
| `enabled` | bool | `true` | Enable the lock screen. |
| `fingerprint` | bool | `true` | Offer fingerprint (PAM) authentication next to the password field. |
| `grace_period_seconds` | int | `0` | Passwordless unlock window after locking (`0` off, `1` to `60`). |
| `lock_before_suspend` | bool | `true` | Lock on logind `PrepareForSleep` before suspend, hibernate or lid-close sleep. |
| `monitors` | string array | `[]` | Connectors that show the lock screen. |
| `tint_color` | color | `"surface"` | Theme color role (`primary`) or hex (`#RRGGBB` / `#RRGGBBAA`). |
| `tint_intensity` | float | `0.3` | Tint strength over the background (`0.0` to `1.0`). |
| `transition` | enum array | `["fade", "wipe", "disc", "stripes", "zoom", "honeycomb", "vortex", "pixel", "diamond", "golden", "melt", "crt"]` | Set of effects to use when locking and unlocking. |
| `transition_duration` | float | `1500.0` | Animation duration in milliseconds (`100` to `30000`). |
| `wallpaper` | string | `""` | Custom lock screen image. |

## `[lockscreen_widgets]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Display widgets on the lock screen. |

## `[lockscreen_widgets.widget.<name>.settings]`

These keys apply to the login box. Other widgets use their [desktop widget settings](desktop.md).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_color` | color | `"surface_container"` | Outer login bar fill. |
| `background_opacity` | float | `0.88` | Outer login bar opacity. |
| `background_radius` | int | `12` | Outer login bar corner radius (logical px). |
| `center_password_text` | bool | `false` | Center password dots and placeholder inside the field. |
| `input_opacity` | float | `1.0` | Password field background opacity. |
| `input_radius` | int | `6` | Password field corner radius (logical px). |
| `layout` | enum | `"regular"` | Login panel layout. |
| `show_caps_lock` | bool | `true` | Show a Caps Lock warning in the status card. |
| `show_keyboard_layout` | bool | `true` | Show the keyboard layout chip (cycles when multiple layouts are available). |
| `show_login_button` | bool | `true` | Show the check button beside the password field. |
| `show_media` | bool | `true` | Show media in the info row. |
| `show_media_controls` | bool | `true` | Show media playback controls (prev, play/pause, next) beside track info. |
| `show_password_reveal` | bool | `true` | Show the eye button that reveals the typed password. |
| `show_session_buttons` | bool | `true` | Show session actions except Lock. |
| `show_unlock_hint` | bool | `true` | Show a hint and sign-in prompts while the lock screen is idle. |
| `show_weather` | bool | `true` | Show weather beside media. |

## `[shell.greeter_sync]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `auto_sync` | bool | `false` | Sync whenever wallpaper, colors, theme mode or desktop font change. |
| `privilege_command` | string | `""` | Wraps or replaces the privilege tool for Sync Now. |
