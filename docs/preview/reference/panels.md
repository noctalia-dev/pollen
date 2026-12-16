---
section: Pollen reference
config: pollen
order: 3
icon: book
label: Panels and launcher
---

# Panels, launcher and clipboard

The launcher, the clipboard and Control Center share panel controls. For clipboard history, see the [shell table](shell.md#shell).

## `[shell.panel]`

| Key | What it controls |
| --- | --- |
| `border_color` | Outline color as a palette name or hex value. |
| `border_width` | Outline width in logical pixels (`0` to `20`). |
| `borders` | Outline floating panels. |
| `clipboard_placement` | Attach the clipboard panel to a bar or let it float. |
| `clipboard_position` | Screen position of the clipboard panel. |
| `control_center_placement` | Attach the control center panel to a bar or let it float. |
| `control_center_position` | Screen position of the control center panel. |
| `floating_layer` | Drawing layer for floating panels. |
| `floating_offset` | Gap in pixels between a floating panel and the bar edge, or the screen edge when pinned. |
| `launcher_placement` | Attach the launcher panel to a bar or let it float. |
| `launcher_position` | Screen position of the launcher panel. |
| `list_item_background` | Filled rounded background behind launcher results and clipboard history rows. |
| `open_near_click_clipboard` | Open the clipboard panel near the clicked widget. |
| `open_near_click_control_center` | Open the control center panel near the clicked widget. |
| `open_near_click_launcher` | Open the launcher panel near the clicked widget. |
| `open_near_click_session` | Open the session panel near the clicked widget. |
| `open_near_click_wallpaper` | Open the wallpaper panel near the clicked widget. |
| `polkit_placement` | Attach the authentication panel to a bar or let it float. |
| `polkit_position` | Screen position of the authentication panel. |
| `session_placement` | Attach the session panel to a bar or let it float. |
| `session_position` | Screen position of the session panel. |
| `shadow` | Drop shadow on attached and floating panels, styled by `[shell.shadow]`. |
| `transparency_mode` | `solid` keeps panels and cards opaque, `soft` makes them lightly translucent, `glass` visibly translucent (card opacity stays readable). |
| `wallpaper_placement` | Attach the wallpaper panel to a bar or let it float. |
| `wallpaper_position` | Screen position of the wallpaper panel. |
| `wallpaper_show_names` | Caption wallpaper picker thumbnails with file names. |

## `[shell.launcher]`

| Key | What it controls |
| --- | --- |
| `app_grid` | Icon grid for applications (including pins), Emoji, Wallpaper, Session, and the provider overview. |
| `auto_paste` | Paste the result after copying from the launcher. |
| `categories` | Show category choices in the Simple layout. |
| `category_icons_only` | Hide text in category filters and the Start Menu sidebar. |
| `colorize_icons` | Tint application and window result icons with `[shell].app_icon_color`. |
| `compact` | Smaller icons, tighter padding, single-line rows without subtitles. |
| `default_view` | First view in the Full layout. Choose `recent`, `pinned`, `all` or `categories`. |
| `fetch_exchange_rates` | Refresh currency rates from libqalculate's third-party online sources. |
| `ignore_mouse` | Ignore hover, clicks, scrolling, and touch inside the launcher and its menus. |
| `layout` | `full`, `simple`, or `startmenu`. |
| `pinned` | Ordered desktop entry IDs for the Pinned view. |
| `provider_prefix` | Common prefix character for every trigger word. |
| `search_position` | Place the Full layout toolbar at the `top` or `bottom`. |
| `show_app_actions` | List searchable `.desktop` actions next to applications, shown with the parent app name. |
| `show_app_origin_indicator` | Package-origin overlays (Flatpak, Snap, Nix, AppImage) on application results. |
| `show_icons` | Application icons in result rows. |
| `show_navigation_labels` | Show tab names in the Full layout when there is room. |
| `show_session_button` | Show the session shortcut. |
| `show_settings_button` | Show the Settings shortcut in Full and Start Menu layouts. |
| `sort_by_usage` | While tracking, boost frequent applications, emoji, panels, wallpapers, and dmenu entries. |
| `track_usage` | Record local history for Recent and usage ordering. |
| `width` | Width in pixels for the Full and Start Menu layouts, from 560 to 1100. |

## `[shell.launcher.providers.<name>]`

The built-in searches include `calculator`, `emoji`, `panels`, `session`, `wallpaper` and `windows`.

| Key | What it controls |
| --- | --- |
| `global` | Also include the provider in un-prefixed search. |
| `prefix` | Trigger word for `calculator`, `emoji`, `panels`, `session`, `wallpaper`, or `windows` (case-insensitive). |

## `[shell.launcher.panels]`

| Key | What it controls |
| --- | --- |
| `ignored` | Panel ids the Panels provider never lists. |

## `[shell.launcher.dmenu.entry.<name>]`

| Key | What it controls |
| --- | --- |
| `command` | Run through `/bin/sh -lc` once per launcher session. Each stdout line is a result. |
| `exec` | Run detached on activation. |
| `freeform` | Make non-empty typed text an activatable result. |
| `global` | Also show results in un-prefixed search. |
| `glyph` | Tabler glyph for every result. |
| `label` | Title in the provider overview. |
| `prefix` | Bare trigger word such as `cmd`, combined with `provider_prefix`. |

## `[shell.window_switcher]`

| Key | What it controls |
| --- | --- |
| `colorize_icons` | Tint app icons with `app_icon_color`. |
| `current_workspace_only` | List only windows of the workspace shown on each monitor. |
| `mru` | List the most recently used windows first. |
| `show_all_outputs` | `false` lists only windows on the monitor where the switcher opens. |
| `show_app_icon` | Show app icons over previews. |
| `show_caption` | Show window titles and app names below previews. |
| `show_count` | Show the current and total window count above previews. |
| `style` | Choose `carousel`, `compact`, `grid` or `icons`. |

## `[control_center]`

| Key | What it controls |
| --- | --- |
| `hidden_tabs` | Tab IDs to hide from the sidebar. |
| `show_avatar_border` | Show the accent ring around the Home tab avatar. |
| `show_session_button` | Show the session shortcut. |
| `show_shortcut_labels` | Show text labels under Home shortcut icons. |
| `sidebar` | Sidebar style for the Home tab. |
| `sidebar_section` | Sidebar style when opening a specific tab directly. |
| `width` | Control Center width in pixels (`600` to `1200`). |

## `[control_center.calendar]`

| Key | What it controls |
| --- | --- |
| `hide_past_events` | Hide today's finished events from the list (other days unaffected). |
| `past_events_threshold_minutes` | With `hide_past_events` on, an event stays visible this many minutes after it ends (0 to 1440). |
| `show_events_card` | Show the event list beside the month grid. |
| `show_events_location` | Show each event's location below its time. |
| `show_week_numbers` | Show ISO 8601 week numbers left of the month grid, numbered by the week each row's Thursday falls in. |

## `[control_center.media]`

| Key | What it controls |
| --- | --- |
| `show_visualizer` | Show the PipeWire audio visualizer beside the playback controls. |

## `[[control_center.shortcuts]]`

| Key | What it controls |
| --- | --- |
| `type` | Shortcut on the Home tab, such as `wifi` or `bluetooth`. |

## `[osd]`

| Key | What it controls |
| --- | --- |
| `background_opacity` | Popup background opacity. |
| `border` | Outline around popup cards. |
| `border_color` | Outline color as a palette name or hex value. |
| `border_width` | Outline width in logical pixels (`0` to `6`). |
| `follow_focused_output` | Show each popup on the focused output and keep it there until it hides. |
| `hide_delay_ms` | Time after each show before the popup starts hiding (`250` to `10000`). |
| `monitors` | Connector names that show the OSD. |
| `offset_x` | Horizontal margin from the screen edge. |
| `offset_y` | Vertical margin from the screen edge. |
| `orientation` | `vertical` gives a taller gauge for volume, brightness and keyboard backlight. |
| `position` | Screen position for horizontal pop-ups. |
| `position_vertical` | Position of vertical pop-ups. |
| `scale` | Size multiplier on top of `ui_scale` (`1.25` is 25% larger). |

## `[osd.kinds]`

Switch individual on-screen indicators on or off.

| Key | What it controls |
| --- | --- |
| `bluetooth` | Bluetooth toggle, including external and IPC changes. |
| `brightness` | Display brightness. |
| `caffeine` | Idle inhibitor toggle. |
| `custom` | Custom popups sent by plugins or scripts. |
| `dnd` | Do Not Disturb toggle. |
| `keyboard_backlight` | Keyboard backlight level. |
| `keyboard_layout` | Keyboard layout changes. |
| `lock_keys` | Caps, Num and Scroll Lock. |
| `media` | MPRIS track changes. |
| `media_volume` | MPRIS per-player volume, independent of `media`. |
| `nightlight` | Night light toggle. |
| `power_profile` | Power profile changes, including external and IPC changes. |
| `privacy` | Microphone, camera or screen share capture starting or stopping. |
| `volume` | Master volume toggle for both output and input popups. |
| `volume_input` | Input (microphone) volume. |
| `volume_output` | Output (speaker) volume. |
| `wifi` | Wi-Fi toggle, including external and IPC changes. |
