---
section: Pollen
config: pollen
order: 8
icon: book
label: Alerts and calendar
---

# Notifications, screenshots, recordings and calendars

Look up settings for [pop-ups](../notifications.md), [screenshots](../screenshots.md), [screen recordings](../screenshots.md#record-your-screen) and [events](../calendar.md).

## `[notification]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_opacity` | float | `0.85` | Opacity of the pop-up background. |
| `border` | bool | `true` | Draw an outline around the pop-up. |
| `border_color` | color | `"outline_variant"` | Outline color as a palette name or hex value. |
| `border_width` | float | `1.0` | Thickness of the outline. |
| `collapse_on_dismiss` | bool | `true` | Close gaps when a pop-up disappears. |
| `colorize_icons` | bool | `false` | Tint application icons in pop-ups. |
| `enable_daemon` | bool | `true` | Handle app notifications. |
| `filter_order` | string array |  | Apply the first matching filter in this list. |
| `follow_focused_output` | bool | `false` | Send pop-ups to the active display and ignore `monitors`. |
| `group_by_app` | bool | `true` | Group history by app and app icon. Sender avatars stay on individual messages. |
| `history_retention_hours` | int | `0` | Hours to keep a message. |
| `keep_dismissed_in_history` | bool | `true` | Keep dismissed messages in history. |
| `max_visible` | int | `0` | Limit simultaneous pop-ups. |
| `monitors` | string array | `[]` | Displays that show pop-ups, by connector name or a whole word from the description, make, model or serial number. Pop-ups appear on every display if the list is empty or none are connected. |
| `offset_x` | int | `20` | Horizontal distance from the edge. |
| `offset_y` | int | `8` | Vertical distance from the edge. |
| `position` | string | `"top_right"` | Screen edge or corner for pop-ups. |
| `scale` | float | `1.0` | Size multiplier for pop-ups. |
| `show_actions` | bool | `true` | Show buttons supplied by the app. |
| `show_app_name` | bool | `true` | Include the sender’s name in a pop-up. |
| `show_progress_bar` | bool | `true` | Show notification progress. |
| `width` | int | `360` | Pop-up width before scaling. |

## `[notification.filter.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `allow_permanent` | bool | `true` | Let the sender request a persistent alert. |
| `allowed_urgencies` | string array | `[]` | Notification levels this filter allows. |
| `bypass_dnd` | bool | `false` | Show this alert during Do Not Disturb. |
| `enabled` | bool | `true` | Apply this rule. |
| `match` | string |  | Match the application, desktop entry or category. |
| `match_content` | string |  | Match the title or body with a regular expression. |
| `override_duration` | int |  | Override the display time in milliseconds. |
| `play_sound` | bool | `true` | Allow a sound. |
| `save_history` | bool | `true` | Keep the message in history. |
| `show_toast` | bool | `true` | Show a pop-up. |

## `[shell.screenshot]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `annotate` | bool | `false` | Open every capture in the annotation editor before saving or copying. |
| `append_mode_suffix` | bool | `true` | Append `-region`, `-annotated`, `-window` or `-desktop` to the name. |
| `confirm_region` | bool | `false` | Confirm with Enter or with Space when it is free. |
| `copy_to_clipboard` | bool | `true` | Also put the PNG on the clipboard. |
| `delete_clears_clipboard` | bool | `true` | Delete in the saved notification also removes the capture from the clipboard and its history. |
| `directory` | string | `""` | Output folder. |
| `filename_pattern` | string | `""` | Time and date pattern for filenames without the extension. |
| `format` | enum | `"png"` | File format for saved screenshots. Choose `png`, `jpeg`, `webp` or `jxl`. |
| `freeze_screen` | bool | `true` | Freeze the desktop before selecting a region or display. |
| `pipe_command` | string | `""` | Command run with `/bin/sh -lc`, for annotators or uploaders (`swappy -f -`, `satty -f -`). |
| `pipe_to_command` | bool | `false` | Pipe the PNG to `pipe_command` on stdin. |
| `quality` | int | `90` | `1` to `100` for JPEG, WebP and JPEG XL. |
| `region_border_width` | float | `2.0` | Selection outline width in logical pixels, from 0 to 20. |
| `region_dim_opacity` | float | `0.65` | Opacity outside the selection, from 0 to 1. |
| `region_modifier` | enum | `"none"` | Hold `super`, `ctrl`, `alt`, `shift` or `space` to move with a left drag or resize with a right drag. With `none`, drag the box or its edges directly. |
| `remember_last_region` | bool | `false` | Pre-select the last region, also after a cancel. |
| `save_to_file` | bool | `true` | Write captures to `directory`. |
| `show_cursor` | bool | `false` | Initial Include Mouse Pointer choice. |
| `show_region_dimensions` | bool | `true` | Show the selection size in pixels. |
| `show_region_hint` | bool | `true` | Show instructions and keyboard shortcuts during selection. |
| `skip_annotate_on_copy_save` | bool | `false` | Bypass the editor when confirming a region with Ctrl+C or Ctrl+S. |

## `[shell.recording]`

These settings apply when you [start a recording](../screenshots.md#record-your-screen). Umbriel’s share picker lets you choose the source each time.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `audio_bitrate` | int | `0` | Audio bitrate in kbps, up to 512. Zero uses the codec default. |
| `audio_codec` | enum | `"opus"` | Audio format, either `opus` or `aac`. |
| `container` | enum | `"mp4"` | Output file format and extension, either `mp4` or `mkv`. |
| `copy_to_clipboard` | bool | `false` | Copy the file to the clipboard after saving a recording or replay clip. |
| `directory` | string | `""` | Output folder. Use an absolute path or a path starting with `~/`. Empty uses the Recordings folder inside your Videos folder. |
| `encoder` | enum | `"gpu"` | Use `gpu` for hardware encoding or `cpu` for software H.264 encoding. |
| `filename_pattern` | string | `""` | Recording name using local time at the start, for example `Talk %Y-%m-%d %H-%M-%S`. Omit the folder and extension. Empty keeps the automatic name. |
| `frame_rate` | int | `60` | Frames per second, from 1 to 240. This is the upper limit for variable frame rates. |
| `frame_rate_mode` | enum | `"vfr"` | Variable (`vfr`), constant (`cfr`) or match the source (`content`). |
| `microphone_device` | string | `""` | PipeWire input node name for recordings. Empty follows the system default. |
| `quality` | enum | `"very_high"` | Video quality preset. Choose `medium`, `high`, `very_high` or `ultra`. |
| `record_desktop_audio` | bool | `true` | Capture the default audio output. |
| `record_microphone` | bool | `false` | Capture the selected input. When desktop audio is on, both sources share a track. |
| `replay_duration` | int | `30` | [Instant replay](../screenshots.md#save-an-instant-replay) length in seconds, from 5 to 3600. Longer clips use more RAM. |
| `replay_filename_pattern` | string | `""` | Like `filename_pattern`, using the time each replay clip is saved. |
| `show_cursor` | bool | `true` | Include the mouse pointer. |
| `video_codec` | enum | `"h264"` | Choose `h264`, `hevc`, `av1`, `vp8` or `vp9`. VP8 requires MKV. With MP4, Pollen uses H.264 for a saved VP8 preference. GPU Screen Recorder may also use H.264 if the GPU lacks support for the selected codec. |

## `[calendar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `dedupe_events` | bool | `false` | Merge an event that appears in more than one calendar. |
| `dedupe_ignore_patterns` | string array | `[]` | Regexes stripped from titles before events are compared. |
| `enabled` | bool | `false` | Turn on calendar sync. |
| `event_date_format` | string | `"%A %e %B"` | Date format for events. |
| `event_time_format` | string | `"%H:%M"` | Time format for events. |
| `refresh_minutes` | int | `15` | Minutes between syncs, from 5 to 240. |

## `[calendar.account.<name>]`

Use a unique ID with lowercase letters, digits and underscores for `<name>`. To [add an account](../calendar.md#connect-a-calendar) without editing a file, use **Settings → Accounts & Calendar**. Keep passwords out of this table. For CalDAV with a password file or client certificate, change the server and username in the file, not in Settings.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `calendars` | string array | `[]` | IDs to sync. Empty follows Google’s sidebar selections or includes every CalDAV or local calendar. |
| `client_cert_file` | string |  | Client certificate for a server that requires one. |
| `client_key_file` | string |  | Private key for the client certificate. |
| `color` | color |  | Optional color role or hex color. |
| `credential_source` | enum | `"secret-service"` | CalDAV password source: `secret-service` for the keyring, or `file` for `password_file`. |
| `name` | string |  | Display name. |
| `password_file` | string |  | File to read when using a file-based password. |
| `path` | string |  | Local calendar directory. Empty uses `$XDG_DATA_HOME/calendars`, usually `~/.local/share/calendars`. |
| `provider` | string |  | `icloud` or `custom`. |
| `server_url` | string |  | HTTPS discovery root for custom CalDAV, or an ICS subscription link (`https`, `http`, `webcal` or `webcals`). Omit for iCloud. |
| `type` | string |  | `caldav`, `google`, `vdir`, or `ics`. |
| `username` | string |  | Account username or email. |

## `[calendar.reminders]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `all_day_digest_time` | string | `"09:00"` | Local time (24-hour `HH:MM`) of one notification listing today's all-day events. Empty turns it off. |
| `default_lead_minutes` | int | `10` | Lead time for events without their own reminder. |
| `enabled` | bool | `true` | Show event reminders. |
| `use_event_reminders` | bool | `true` | Honor per-event reminders. |
