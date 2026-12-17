---
section: Pollen reference
config: pollen
order: 10
icon: book
label: Idle and lock screen
---

# Idle actions, session menu and lock screen

Pollen runs the idle timers. The greeter displays the lock screen. These settings apply to your session. To choose when to lock the screen and when to turn it off, see [Battery and sleep](../power.md).

## `[idle]`

| Key | What it controls |
| --- | --- |
| `behavior_order` | Names of idle actions in order. |
| `pre_action_fade_seconds` | How long the screen fades before an idle action. |

## `[idle.behavior.<name>]`

| Key | What it controls |
| --- | --- |
| `action` | Choose `lock`, `screen_off`, `suspend`, `lock_and_suspend` or `command`. |
| `command` | Command to run for a custom idle action. |
| `enabled` | Enable or disable this behavior. |
| `lock_before_suspend` | For `action = "suspend"`, lock the session first (equivalent to `action = "lock_and_suspend"`). |
| `locked_timeout` | Delay while locked. Set to zero to use `timeout`. |
| `resume_command` | Optional shell command to run when activity resumes. |
| `timeout` | Seconds of inactivity before the action runs. Fractions are allowed. |

## `[shell.session]`

| Key | What it controls |
| --- | --- |
| `grid` | Show the session actions in a grid. |
| `grid_columns` | Actions per row when `grid` is `true` (`1` to `5`). |
| `show_shortcuts` | Show each action's keyboard shortcut at its top right corner. |

## `[[shell.session.actions]]`

| Key | What it controls |
| --- | --- |
| `action` | `lock`, `logout`, `suspend`, `lock_and_suspend`, `reboot`, `reboot_uefi`, `shutdown` or `command` (custom entry). |
| `command` | Run with `/bin/sh -c` instead of the built-in handler. |
| `countdown_seconds` | First activation starts a countdown on the button. Activate again to run now. Escape or moving to another entry cancels. |
| `enabled` | `false` hides the button. |
| `glyph` | Bar-style icon id. |
| `label` | Button label (otherwise translated defaults). |
| `lockscreen_shortcut` | Key that triggers the action from the lock screen. |
| `shortcut` | Key or key combination that runs the action in the open menu. |
| `variant` | Appearance of the button. |

## `[lockscreen]`

| Key | What it controls |
| --- | --- |
| `allow_empty_password` | Let Enter submit an empty password (some security-key PAM stacks). |
| `blur_intensity` | Background blur (`0.0` to `1.0`). |
| `blurred_desktop` | Capture each output before locking and use it as the background. |
| `dnd` | Enable Do Not Disturb while locked and restore it on unlock. |
| `edge_smoothness` | Feathering at transition edges (`0.0` to `1.0`). |
| `enabled` | Enable the lock screen. |
| `fingerprint` | Offer fingerprint (PAM) authentication next to the password field. |
| `grace_period_seconds` | Passwordless unlock window after locking (`0` off, `1` to `60`). |
| `lock_before_suspend` | Lock on logind `PrepareForSleep` before suspend, hibernate or lid-close sleep. |
| `monitors` | Connectors that show the lock screen. |
| `tint_color` | Theme color role (`primary`) or hex (`#RRGGBB` / `#RRGGBBAA`). |
| `tint_intensity` | Tint strength over the background (`0.0` to `1.0`). |
| `transition` | Set of effects to use when locking and unlocking. |
| `transition_duration` | Animation duration in milliseconds (`100` to `30000`). |
| `wallpaper` | Custom lock screen image. |

## `[lockscreen_widgets]`

| Key | What it controls |
| --- | --- |
| `enabled` | Display widgets on the lock screen. |

## `[lockscreen_widgets.widget.<name>.settings]`

These keys apply to the login box. Other widgets use their [desktop widget settings](desktop.md).

| Key | What it controls |
| --- | --- |
| `background_color` | Outer login bar fill. |
| `background_opacity` | Outer login bar opacity. |
| `background_radius` | Outer login bar corner radius (logical px). |
| `center_password_text` | Center password dots and placeholder inside the field. |
| `input_opacity` | Password field background opacity. |
| `input_radius` | Password field corner radius (logical px). |
| `layout` | Login panel layout. |
| `show_caps_lock` | Show a Caps Lock warning in the status card. |
| `show_keyboard_layout` | Show the keyboard layout chip (cycles when multiple layouts are available). |
| `show_login_button` | Show the check button beside the password field. |
| `show_media` | Show media in the info row. |
| `show_media_controls` | Show media playback controls (prev, play/pause, next) beside track info. |
| `show_password_reveal` | Show the eye button that reveals the typed password. |
| `show_session_buttons` | Show session actions except Lock. |
| `show_unlock_hint` | Show a hint and sign-in prompts while the lock screen is idle. |
| `show_weather` | Show weather beside media. |

## `[shell.greeter_sync]`

| Key | What it controls |
| --- | --- |
| `auto_sync` | Sync whenever wallpaper, colors, theme mode or desktop font change. |
| `privilege_command` | Wraps or replaces the privilege tool for Sync Now. |
