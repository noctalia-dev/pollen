---
section: Pollen reference
config: pollen
order: 8
icon: book
label: Alerts and calendar
---

# Notifications, screenshots and calendars

Look up settings for [pop-ups](../notifications.md), [captured images](../screenshots.md) and [events](../calendar.md).

## `[notification]`

| Key | What it controls |
| --- | --- |
| `background_opacity` | Opacity of the pop-up background. |
| `border` | Draw an outline around the pop-up. |
| `border_color` | Outline color as a palette name or hex value. |
| `border_width` | Thickness of the outline. |
| `collapse_on_dismiss` | Close gaps when a pop-up disappears. |
| `colorize_icons` | Tint application icons in pop-ups. |
| `enable_daemon` | Handle app notifications. |
| `filter_order` | Apply the first matching filter in this list. |
| `follow_focused_output` | Send pop-ups to the active display. |
| `group_by_app` | Group history by sender. |
| `history_retention_hours` | Hours to keep a message. |
| `keep_dismissed_in_history` | Keep dismissed messages in history. |
| `layer` | Drawing layer for pop-ups. |
| `max_visible` | Limit simultaneous pop-ups. |
| `monitors` | Displays that can show notifications. |
| `newest_on_edge` | Place the newest pop-up nearest the screen edge. |
| `offset_x` | Horizontal distance from the edge. |
| `offset_y` | Vertical distance from the edge. |
| `position` | Screen edge or corner for pop-ups. |
| `scale` | Size multiplier for pop-ups. |
| `show_actions` | Show buttons supplied by the app. |
| `show_app_name` | Include the sender’s name in a pop-up. |
| `show_progress_bar` | Show notification progress. |
| `width` | Pop-up width before scaling. |

## `[notification.filter.<name>]`

| Key | What it controls |
| --- | --- |
| `allow_permanent` | Let the sender request a persistent alert. |
| `allowed_urgencies` | Notification levels this filter allows. |
| `bypass_dnd` | Show this alert during Do Not Disturb. |
| `enabled` | Apply this rule. |
| `match` | Match the application, desktop entry or category. |
| `match_content` | Match the title or body with a regular expression. |
| `override_duration` | Override the display time in milliseconds. |
| `play_sound` | Allow a sound. |
| `save_history` | Keep the message in history. |
| `show_toast` | Show a pop-up. |

## `[shell.screenshot]`

| Key | What it controls |
| --- | --- |
| `annotate` | Open every capture in the annotation editor before saving or copying. |
| `append_mode_suffix` | Append `-region`, `-annotated`, `-window` or `-desktop` to the name. |
| `confirm_region` | Confirm region captures with Enter or Space. |
| `copy_to_clipboard` | Also put the PNG on the clipboard. |
| `delete_clears_clipboard` | Delete in the saved notification also removes the capture from the clipboard and its history. |
| `directory` | Output folder. |
| `filename_pattern` | Time and date pattern for filenames without the extension. |
| `format` | File format for saved screenshots. Choose `png`, `jpeg`, `webp` or `jxl`. |
| `freeze_screen` | Freeze the desktop before region selection. |
| `pipe_command` | Command run with `/bin/sh -lc`, for annotators or uploaders (`swappy -f -`, `satty -f -`). |
| `pipe_to_command` | Pipe the PNG to `pipe_command` on stdin. |
| `quality` | `1` to `100` for JPEG, WebP and JPEG XL. |
| `region_border_width` | Border width around the selected region. |
| `region_dim_opacity` | Opacity of the dimmed area around the region (`0.0` to `1.0`). |
| `region_modifier` | Key to hold while adjusting a capture area, such as `shift` or `space`. |
| `remember_last_region` | Pre-select the last region, also after a cancel. |
| `save_to_file` | Write captures to `directory`. |
| `show_cursor` | Initial Include Mouse Pointer choice. |
| `show_region_dimensions` | Show a size tooltip while resizing or moving. |
| `show_region_hint` | Show the confirm hint with keybinds. |
| `skip_annotate_on_copy_save` | Skip the annotation editor when using Copy or Save during region selection. |

## `[calendar]`

| Key | What it controls |
| --- | --- |
| `dedupe_events` | Merge an event that appears in more than one calendar. |
| `dedupe_ignore_patterns` | Regexes stripped from titles before events are compared. |
| `enabled` | Turn on calendar sync. |
| `event_date_format` | Date format for events. |
| `event_time_format` | Time format for events. |
| `refresh_minutes` | Minutes between syncs. |

## `[calendar.account.<name>]`

| Key | What it controls |
| --- | --- |
| `calendars` | IDs of calendars to sync. Leave empty for all selected calendars. |
| `client_cert_file` | Client certificate for a server that requires one. |
| `client_key_file` | Private key for the client certificate. |
| `color` | Optional color role or hex color. |
| `credential_source` | Where to read the account password. |
| `name` | Display name. |
| `password_file` | File to read when using a file-based password. |
| `path` | Calendar directory. |
| `provider` | `icloud` or `custom`. |
| `server_url` | CalDAV discovery root, or the ICS URL. |
| `type` | `caldav`, `google`, `vdir`, or `ics`. |
| `username` | Account username or email. |

## `[calendar.reminders]`

| Key | What it controls |
| --- | --- |
| `all_day_digest_time` | Local time (24-hour `HH:MM`) of one notification listing today's all-day events. |
| `default_lead_minutes` | Lead time for events without their own reminder. |
| `enabled` | Show event reminders. |
| `use_event_reminders` | Honor per-event reminders. |
