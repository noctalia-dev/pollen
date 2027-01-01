---
section: Pollen Desktop
config: pollen
order: 3
icon: book
---

# Panels and launcher

The launcher, clipboard, Control Center, session menu, wallpaper picker and workspace layout panel share placement controls. For clipboard history, see the [shell table](shell.md#shell).

Toggle a panel again while it closes to reopen it in place. In the launcher, you can keep typing your search where you left off.

Two choices decide where a panel opens:

- **Position** names a place on the screen. `auto` follows the bar you clicked. If you used a shortcut or Settings, it follows the bar with that panel’s widget, or the first bar if none has it.
- **Style** (`*_placement`) decides how it sits there. `attached` joins whatever is at that edge: a bar, the [screen frame](shell.md#shell.screen_frame.thickness) or the display edge. `floating` keeps a gap and never covers the frame.

For example, an attached launcher at `bottom_left` fills the bottom left corner even if you open it from the top bar. If the dock is in the way, the panel opens on top of the dock. An attached panel at `center` follows the bar.

On a large screen, turn on **Open near the clicked widget** to save a trip across it. Clicking a bar widget then opens the panel beside that widget. Shortcuts still open it at its position.

Choose all of this for each panel on a picture of your screen in **Settings → Bars & Panels → Panels**.

Attached panels use the [same appearance as all bars and the screen frame](shell.md#shell-material). A floating panel uses its own style. To make `auto` always use a particular bar, set `panel_anchor_bar` in `[shell]` to its name.

When bars stack on the same edge, the panel opens on the desktop side of the stack and joins the bar it touches.

## `[shell.panel]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_opacity` | float | `1.0` | Background opacity of floating panels and the lock screen panel, from `0.0` (transparent) to `1.0` (opaque). Cards inside are slightly more opaque. |
| `border_color` | color | `"outline_variant"` | Outline color as a palette name or hex value. |
| `border_width` | float | `1.0` | Outline width in logical pixels (`0` to `20`). |
| `borders` | bool | `true` | Outline floating panels. |
| `clipboard_placement` | enum | `"floating"` | Attach the clipboard panel to a bar or let it float. |
| `clipboard_position` | string | `"center"` | Screen position of the clipboard panel. |
| `control_center_placement` | enum | `"attached"` | Attach the control center panel to a bar or let it float. |
| `control_center_position` | string | `"auto"` | Screen position of the control center panel. |
| `floating_offset` | int | `8` | Gap in pixels between a floating panel and the bar, screen frame or display edge. |
| `launcher_placement` | enum | `"floating"` | Attach the launcher panel to a bar or let it float. |
| `launcher_position` | enum | `"center"` | Screen position of the launcher panel. |
| `list_item_background` | bool | `false` | Filled rounded background behind launcher results and clipboard history rows. |
| `open_near_click_clipboard` | bool | `false` | Open the clipboard panel near the clicked widget. |
| `open_near_click_control_center` | bool | `false` | Open the control center panel near the clicked widget. |
| `open_near_click_launcher` | bool | `false` | Open the launcher panel near the clicked widget. |
| `open_near_click_session` | bool | `false` | Open the session panel near the clicked widget. |
| `open_near_click_wallpaper` | bool | `false` | Open the wallpaper panel near the clicked widget. |
| `open_near_click_workspace_layout` | bool | `false` | Open the workspace layout panel near the clicked widget. |
| `session_placement` | enum | `"attached"` | Attach the session panel to a bar or let it float. |
| `session_position` | string | `"auto"` | Screen position of the session panel. |
| `shadow` | bool | `true` | Use the window shadow on floating panels. |
| `wallpaper_placement` | enum | `"attached"` | Attach the wallpaper panel to a bar or let it float. |
| `wallpaper_position` | string | `"auto"` | Screen position of the wallpaper panel. |
| `workspace_layout_placement` | enum | `"attached"` | Attach the workspace layout panel to a bar or let it float. |
| `workspace_layout_position` | string | `"auto"` | Screen position of the workspace layout panel. |

## `[shell.launcher]`

Full, Simple and Start Menu keep the same panel size while you switch categories, change views or search. The picker opened by `pollen-msg dmenu` sizes itself to the initial list and keeps that height while you filter.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `app_grid` | bool | `false` | Icon grid for applications (including pins), Emoji, Wallpaper, Session, and the provider overview. |
| `auto_paste` | enum | `"auto"` | Paste the result after copying from the launcher. |
| `categories` | bool | `true` | Show category choices in the Simple layout. |
| `category_icons_only` | bool | `false` | Always hide text in category filters and the Start Menu sidebar. Horizontal filters also switch to icons when the labels would be cut off. |
| `colorize_icons` | bool | `false` | Tint application and window result icons with `[shell].app_icon_color`. |
| `compact` | bool | `false` | Smaller icons, tighter padding, single-line rows without subtitles. |
| `default_view` | enum | `"recent"` | First view in the Full layout. Choose `recent`, `pinned`, `all` or `categories`. |
| `fetch_exchange_rates` | bool | `true` | Refresh currency rates from libqalculate's third-party online sources. |
| `ignore_mouse` | bool | `false` | Ignore hover, clicks, scrolling, and touch inside the launcher and its menus. |
| `layout` | enum | `"full"` | `full`, `simple`, or `startmenu`. |
| `pinned` | string array | `[]` | Ordered desktop entry IDs for the Pinned view. |
| `provider_prefix` | string | `"/"` | Common prefix character for every trigger word. |
| `search_position` | enum | `"bottom"` | Place the Full layout toolbar at the `top` or `bottom`. |
| `show_app_actions` | bool | `false` | List searchable `.desktop` actions next to applications, shown with the parent app name. |
| `show_app_origin_indicator` | bool | `true` | Package-origin overlays (Flatpak, Snap, Nix, AppImage) on application results. |
| `show_icons` | bool | `true` | Application icons in result rows. |
| `show_navigation_labels` | bool | `true` | Show tab names in the Full layout when there is room. |
| `show_session_button` | bool | `true` | Show the session shortcut. |
| `show_settings_button` | bool | `true` | Show the Settings shortcut in Full and Start Menu layouts. |
| `sort_by_usage` | bool | `true` | Count how often applications, emoji, panels, wallpapers and custom list items are opened, and boost frequent ones. When off, new uses are not counted. Recent still updates. |
| `width` | int | `760` | Width in pixels for the Full and Start Menu layouts, from 560 to 1100. |

## `[shell.launcher.providers.<name>]`

The built-in searches include `calculator`, `emoji`, `panels`, `session`, `wallpaper` and `windows`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `global` | bool |  | Also include the provider in un-prefixed search. |
| `prefix` | string |  | Trigger word for `calculator`, `emoji`, `panels`, `session`, `wallpaper`, or `windows` (case-insensitive). |

## `[shell.launcher.panels]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `ignored` | string array | `["polkit", "launcher"]` | Panel ids the Panels provider never lists. |

## `[shell.launcher.lists.<name>]`

A custom list adds your own results to the launcher. For example, an SSH host picker:

```toml
[shell.launcher.lists.ssh]
name = "SSH hosts"
trigger = "ssh"
glyph = "server"
items = "awk '/^Host /{print $2}' ~/.ssh/config"
on_pick = "kitty ssh {item}"
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `allow_typed` | bool | `false` | Let Enter pick the typed text itself as `{item}`. |
| `glyph` | string | `"terminal"` | Tabler glyph for every item. |
| `items` | string | `""` | Command run through `/bin/sh -lc`. Each output line is an item; `title<TAB>detail` adds a subtitle. It runs the first time the list is searched in a launcher session, never in the background. |
| `name` | string |  | Title in the launcher overview. Defaults to `<name>`. |
| `on_pick` | string |  | Command run when an item is picked, with `{item}` and `{query}` replaced (shell-quoted). Without it, the item is copied to the clipboard. |
| `show_in_search` | bool | `false` | Also mix the items into the normal search. The `items` command then runs in every launcher session where you type, so keep it fast. |
| `trigger` | string |  | Word that opens the list, combined with `provider_prefix`: `ssh` means `/ssh`. |

## `[control_center]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `show_avatar_border` | bool | `true` | Show a border around the Home avatar. |
| `show_session_button` | bool | `true` | Show the session button on the profile card. |
| `show_tile_labels` | bool | `true` | Show the name and current status beside each Home tile icon. |
| `home_left` | string array | Below | Left column of Home, from top to bottom. |
| `home_right` | string array | Below | Right column of Home, from top to bottom. |

The default [Home layout](../../controls.md#customize-home) is:

```toml
[control_center]
home_left = ["clock", "battery", "weather", "calendar", "media"]
home_right = [
  "profile", "spacer",
  "tile:wifi", "tile:bluetooth", "tile:notification", "tile:nightlight",
  "tile:recorder", "tile:power_profile", "spacer",
  "volume", "microphone", "brightness", "spacer", "system"
]
```

Add as many spacers as you like in either column. Use each other ID only once across both columns. Omit a column to use its default or set it to `[]` to hide it. Home skips unavailable controls without removing their IDs.

- **Cards** take a full row: `clock`, `battery`, `weather`, `calendar`, `media`, `profile`, `volume`, `microphone`, `brightness`, `system`.
- **Flexible spacer** (`spacer`) takes up spare height in its column. Place it before `system` to keep the system readings at the bottom.
- **Tiles** share a row in pairs until a card starts a new row. An unpaired tile fills the row. Use `tile:wifi`, `tile:bluetooth`, `tile:nightlight`, `tile:notification`, `tile:dark_mode`, `tile:caffeine`, `tile:audio`, `tile:mic_mute`, `tile:power_profile`, `tile:media`, `tile:weather`, `tile:system`, `tile:keyboard_layout`, `tile:recorder`, `tile:replay`, `tile:wallpaper`, `tile:session`, `tile:clipboard`.
- **Plugin controls** use their full ID, for example `test/recorder:counter`. The [plugin](extensions.md#control-center-controls) chooses whether it provides a tile or a card.

If you used `[[control_center.shortcuts]]`, add those tiles to the columns yourself. For example, replace `type = "wifi"` with `"tile:wifi"` in the list. Rename `show_shortcut_labels` to `show_tile_labels`.

## `[control_center.calendar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `hide_past_events` | bool | `false` | Hide today's finished events from the list (other days unaffected). |
| `past_events_threshold_minutes` | int | `30` | With `hide_past_events` on, an event stays visible this many minutes after it ends (0 to 1440). |
| `show_events_card` | bool | `true` | Show the event list beside the month grid. |
| `show_events_location` | bool | `false` | Show each event's location below its time. |
| `show_week_numbers` | bool | `false` | Show ISO 8601 week numbers left of the month grid, numbered by the week each row's Thursday falls in. |

## `[control_center.media]`

In **Now Playing**, open the player menu in the top right to pin a specific app or choose **Follow active player** to switch automatically. The same menu lets you turn **Show visualizer** on or off.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `show_visualizer` | bool | `true` | Show the audio visualizer wave along the bottom of the media view. |

## `[osd]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_opacity` | float | `0.85` | Popup background opacity. |
| `border` | bool | `true` | Outline around popup cards. |
| `border_color` | color | `"outline_variant"` | Outline color as a palette name or hex value. |
| `border_width` | float | `1.0` | Outline width in logical pixels (`0` to `6`). |
| `enabled` | bool | `true` | Turn on-screen indicators on or off. |
| `follow_focused_output` | bool | `false` | Show each popup on the focused output and keep it there until it hides. Ignores `monitors`. |
| `hide_delay_ms` | int | `1400` | Time after each show before the popup starts hiding (`250` to `10000`). |
| `monitors` | string array | `[]` | Displays that show the OSD, by connector name or a whole word from the description, make, model or serial number. The OSD appears on every display if the list is empty or none are connected. |
| `offset_x` | int | `20` | Horizontal margin from the screen edge. |
| `offset_y` | int | `8` | Vertical margin from the screen edge. |
| `orientation` | string | `"horizontal"` | `vertical` gives a taller gauge for volume, brightness and keyboard backlight. |
| `position` | string | `"top_center"` | Screen position for horizontal pop-ups. |
| `position_vertical` | string | `"top_center"` | Position of vertical pop-ups. |
| `scale` | float | `1.0` | Size multiplier on top of `ui_scale` (`1.25` is 25% larger). |

## `[osd.kinds]`

Switch individual on-screen indicators on or off.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bluetooth` | bool | `true` | Bluetooth toggle, including external and IPC changes. |
| `brightness` | bool | `true` | Display brightness. |
| `caffeine` | bool | `true` | Idle inhibitor toggle. |
| `custom` | bool | `true` | Custom popups sent by plugins or scripts. |
| `dnd` | bool | `true` | Do Not Disturb toggle. |
| `keyboard_backlight` | bool | `true` | Keyboard backlight level. |
| `keyboard_layout` | bool | `true` | Keyboard layout changes. |
| `lock_keys` | bool | `true` | Caps, Num and Scroll Lock. |
| `media` | bool | `true` | MPRIS track changes. |
| `media_volume` | bool | `true` | MPRIS per-player volume, independent of `media`. |
| `nightlight` | bool | `true` | Night light toggle. |
| `power_profile` | bool | `true` | Power profile changes, including external and IPC changes. |
| `privacy` | bool | `true` | Microphone, camera or screen share capture starting or stopping. |
| `submap` | bool | `false` | Entering, switching or leaving an Umbriel shortcut submap. |
| `volume` | bool | `true` | Master volume toggle for both output and input popups. |
| `volume_input` | bool | `true` | Input (microphone) volume. |
| `volume_output` | bool | `true` | Output (speaker) volume. |
| `wifi` | bool | `true` | Wi-Fi toggle, including external and IPC changes. |
