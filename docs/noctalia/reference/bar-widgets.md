---
section: Reference
order: 6
icon: book
label: Bar widget keys
---

# Bar widget settings by type

A bar can refer to a built-in widget by its type. For two clocks, give each a name such as `[widget.local]` and `[widget.away]` and set `type = "clock"` in both. See [shared widget settings](bars.md#widget-name) for size, labels and click actions.

## `[widget.active_window]`

| Key | What it controls |
| --- | --- |
| `colorize_icons` | Tint the application icon with `shell.app_icon_color`. |
| `display` | Choose an icon, a label or both for a horizontal bar. |
| `empty_label` | Text for the widget when there is no active window. |
| `icon_size` | Icon size in pixels. |
| `max_length` | Maximum widget length in pixels. |
| `min_length` | Minimum widget length in pixels. |
| `show_empty_label` | When enabled, show "No active window" instead of hiding the widget when no window is focused. |
| `title_scroll` | When to scroll long window titles. Choose `none`, `always` or `on_hover`. |

## `[widget.audio_visualizer]`

| Key | What it controls |
| --- | --- |
| `bands` | Number of spectrum bands. |
| `centered` | Center bars on the cross axis instead of aligning them to the edge. |
| `color_1` | First gradient color role or hex value. |
| `color_2` | Second gradient color role or hex value. |
| `mirrored` | Mirror the spectrum around the center line. |
| `show_wave` | Render the spectrum as a smooth filled wave instead of discrete bars, with a smaller echo wave in `color_2`. |
| `show_when_idle` | Keep the widget visible even when no media is playing. |
| `width` | Widget width in screen pixels. |

## `[widget.battery]`

| Key | What it controls |
| --- | --- |
| `device` | UPower device selector. |
| `display_mode` | `"none"` hides the icon, `"glyph"` shows a glyph icon, and `"graphic"` draws a rectangular battery shape with an animated fill level. |
| `glyph_position` | Place the glyph `"before"` or `"after"` the label. |
| `hide_when_full` | Hide the widget when fully charged. |
| `hide_when_plugged` | Hide the widget while connected to AC power. |
| `label_content` | Show the battery percentage, remaining time or power draw. |
| `peek` | Show only the glyph and reveal the label on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_label` | Show the label next to the glyph. |
| `warning_color` | Color applied when charge is at or below the matching global/per-device `[battery]` warning threshold. |

## `[widget.bluetooth]`

| Key | What it controls |
| --- | --- |
| `glyph_position` | Place the icon `"before"` or `"after"` the device name. |
| `hide_when_adapter_off` | Hide the widget when the adapter is powered off. |
| `hide_when_no_connected_device` | Hide the widget when no Bluetooth device is connected. |
| `peek` | Show only the icon and reveal the device name on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_label` | Show the connected device name next to the icon. |

## `[widget.brightness]`

| Key | What it controls |
| --- | --- |
| `glyph_position` | Place the glyph `"before"` or `"after"` the percentage. |
| `peek` | Show only the glyph and reveal the percentage on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | Show the brightness glyph. |
| `show_label` | Show the brightness percentage next to the glyph (horizontal and vertical bars). |
| `show_when_unavailable` | Keep the widget visible with a subdued glyph when this monitor has no brightness control. |

## `[widget.clipboard]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.clock]`

| Key | What it controls |
| --- | --- |
| `format` | Time pattern, for example `%H:%M` or `%I:%M %p`. |
| `timezone` | Time zone such as `Europe/Berlin`. Leave empty to follow the system. |
| `tooltip_format` | Optional format shown when mouse is hovered over the clock widget. |
| `vertical_format` | Format used when the bar is vertical. |

## `[widget.color_picker]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.control-center]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget Color setting (same as the glyph fallback). |
| `glyph` | Icon name or Unicode code point. |

## `[widget.custom_button]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |
| `glyph_position` | Place the glyph or image `"before"` or `"after"` the label. |
| `label` | Optional text label shown next to the glyph or image. |
| `peek` | Show only the glyph or image and reveal the label on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `tooltip` | Optional hover tooltip. |

## `[widget.keyboard_layout]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget glyph color. |
| `display` | `"short"` = compact code. `"full"` = full layout name. |
| `glyph` | Icon name or Unicode code point. |
| `glyph_position` | Place the glyph `"before"` or `"after"` the label. |
| `hide_when_single_layout` | Hide the widget unless more than one keyboard layout is configured. |
| `peek` | Show only the glyph and reveal the label on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | Show the keyboard glyph or custom image. |
| `show_label` | Show the layout text label next to the keyboard glyph. |

## `[widget.launcher]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget Color setting (same as the glyph fallback). |
| `glyph` | Icon name or Unicode code point. |

## `[widget.lock_keys]`

| Key | What it controls |
| --- | --- |
| `display` | `"short"` (`C N S`) or `"full"` (`Caps Num Scroll`). |
| `hide_when_off` | Hide each indicator when it is off. |
| `show_caps_lock` | Show the Caps Lock indicator. |
| `show_num_lock` | Show the Num Lock indicator. |
| `show_scroll_lock` | Show the Scroll Lock indicator. |

## `[widget.media]`

| Key | What it controls |
| --- | --- |
| `album_art_only` | Only show the cover art on horizontal bars. |
| `art_size` | Artwork size in pixels before scale. |
| `artist_first` | Place the artist before the title on horizontal bars. |
| `circular_album_art` | Draw the album artwork as a full circle instead of using the bar capsule radius (hidden when `hide_album_art` is enabled). |
| `glyph_position` | Place artwork or the media glyph `"before"` or `"after"` the track text. |
| `hide_album_art` | Hide the album artwork (horizontal bars). |
| `hide_artist` | Only show the track title on horizontal bars. |
| `hide_when_idle` | Hide the widget while the active MPRIS player is paused or stopped. |
| `hide_when_no_media` | Hide the widget when no MPRIS player is active. |
| `max_length` | Maximum widget length in pixels (hidden when `album_art_only` is enabled). |
| `min_length` | Minimum widget length in pixels (hidden when `album_art_only` is enabled). |
| `peek` | Reveal track text on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `rotate_album_art` | Rotate the album artwork while media is playing (hidden when `hide_album_art` is enabled). |
| `title_scroll` | When to scroll long track titles. Choose `none`, `always`, `on_hover` or `while_playing`. |

## `[widget.network]`

| Key | What it controls |
| --- | --- |
| `glyph_position` | Place the glyph `"before"` or `"after"` its label. |
| `peek` | Show only status glyphs and reveal the enabled labels on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_label` | Show the SSID or interface name next to the glyph. |
| `show_vpn_label` | Show the VPN name when `vpn_status` is `"replace"` or `"both"` and labels are enabled. |
| `vpn_status` | Use `replace` for a shield, `both` for both icons or `hidden` for no VPN indicator. |

## `[widget.notifications]`

| Key | What it controls |
| --- | --- |
| `hide_when_no_unread` | Hide the widget when there are no unread notifications. |

## `[widget.privacy]`

| Key | What it controls |
| --- | --- |
| `active_color` | Color role (or fixed hex) for an icon while that device is in use. |
| `hide_inactive` | Hide idle icons, and hide the whole widget when nothing is being captured. |
| `icon_spacing` | Spacing between the indicator icons in pixels (0 to 48). |
| `inactive_color` | Color role (or fixed hex) for an idle icon (when `hide_inactive` is off). |

## `[widget.screenshot]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.session]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.settings]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.spacer]`

| Key | What it controls |
| --- | --- |
| `expand` | Grow into an equal share of the lane's free space. |
| `interactive` | Let the widget respond to pointer actions and show hover information. |
| `length` | Spacer length in screen pixels. |

## `[widget.sysmon]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the same dynamic color the glyph would use. |
| `custom_label` | Custom text displayed beside the stat glyph or custom image. |
| `glyph` | Custom bar glyph name (Noctalia alias, Tabler icon name, or `U+` / `0x` codepoint). |
| `glyph_position` | Place the glyph or custom image and custom label group before or after the value or visualization. |
| `highlight_color` | Color role (or fixed hex) the value tints toward as the stat rises past its activity/critical thresholds. |
| `interface` | Network interface to measure. Leave empty for the combined rate. |
| `label_min_width` | Minimum width of the value next to a gauge. Zero sizes it automatically. |
| `label_show_units` | Include units such as `%`, `GiB`, or `°C` in the text value. |
| `network_speed_compact` | Use short unit suffixes such as `1.2M` instead of `1.2 MB/s` for `net_rx`/`net_tx`. |
| `network_speed_decimal_places` | Number of decimal places for compact `net_rx`/`net_tx` values, from `0` to `3`. |
| `network_speed_unit` | Unit used to display network transfer rates. |
| `path` | Mount path for `disk_used_pct`, `disk_used`, `disk_free_pct`, or `disk_free` (ignored otherwise). |
| `peek` | Show only the glyph group and reveal the visualization and value on hover, on the side set by `glyph_position`. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_cpu_cores` | Show one CPU usage gauge per logical core. |
| `show_glyph` | Show the stat glyph or custom image. |
| `show_value` | Show the current text value. |
| `stat` | Which stat to display. |
| `visualization` | Choose a `gauge`, a `graph` or `none`. |

## `[widget.taskbar]`

| Key | What it controls |
| --- | --- |
| `active_indicator_color` | Color of the active window indicator (dot, title underline, or focused dot in `dots` mode). |
| `active_opacity` | Opacity of the icon for the active (focused) window. |
| `colorize_icons` | Tint regular application icons with `shell.app_icon_color`. |
| `empty_color` | Workspace disc fill when empty (shown at reduced opacity). |
| `focused_color` | Workspace disc fill when active (same roles as the workspaces widget). |
| `focused_output_only` | Highlight the active workspace on the focused display only. |
| `group_by_workspace` | Group icons into workspace capsules when per-window workspace assignment is available. |
| `group_single_icon_per_app` | Combine windows from the same app into one icon per workspace. |
| `hidden_workspaces` | Workspace names whose windows, and capsules when `group_by_workspace` is on, are left out of the taskbar. |
| `hide_empty_workspaces` | When `group_by_workspace` is on, do not show capsules for workspaces that have no windows in the taskbar list. |
| `icon_scale` | Scale taskbar application icons relative to their default size. |
| `inactive_opacity` | Opacity of icons for inactive (unfocused) windows. |
| `item_spacing` | Space between taskbar items in logical pixels when workspace grouping is off. |
| `label_source` | Use names or numbers as workspace labels. |
| `minimal` | With workspace grouping and labels enabled, draw text-only labels without colored disc backgrounds. |
| `occupied_color` | Workspace disc fill when occupied. |
| `only_active_workspace` | Show only windows on the active workspace for each relevant monitor. |
| `pinned` | Desktop entry IDs to keep on the flat taskbar when not running. |
| `pinned_opacity` | Opacity multiplier for pinned apps that are not running. |
| `prefer_symbolic_icons` | Prefer `-symbolic` application icons from the active icon theme and fall back to regular icons. |
| `show_active_indicator` | Show a small dot below the active window icon in the taskbar. |
| `show_all_outputs` | Include windows from all monitors. |
| `show_running` | Show running windows that are not in `pinned`. |
| `show_window_title` | Show each window title next to its icon on horizontal bars. |
| `show_workspace_label` | When `group_by_workspace` is on, show the workspace tag pill on each capsule. |
| `taskbar_max_width` | Maximum width of the taskbar in pixels. |
| `urgent_color` | Workspace disc fill when urgent. |
| `window_title_max_width` | Maximum width of each window title in pixels when titles are enabled. |
| `workspace_group_active_border_color` | Border color of the active workspace group. |
| `workspace_group_capsule` | Draw the background/border capsule around each workspace group. |
| `workspace_group_content` | Show app `icons`, a window `count` or a row of `dots` for each workspace. |
| `workspace_group_inactive_border_color` | Border color of inactive workspace groups. |
| `workspace_label_placement` | Where to put labels when grouping apps by workspace. |

## `[widget.text]`

| Key | What it controls |
| --- | --- |
| `text` | Text shown on the bar. |

## `[widget.tray]`

| Key | What it controls |
| --- | --- |
| `colorize_icons` | Tint application icons in the bar and drawer with `shell.app_icon_color`. |
| `detached_panel` | Open the drawer as a floating panel instead of anchoring it to the bar edge. |
| `drawer` | Replace inline tray icons with a tray button that opens a tray drawer panel. |
| `drawer_background_opacity` | Background opacity of the floating drawer panel when `detached_panel = true` (`0.0` to `1.0`). |
| `drawer_columns` | Number of tray icons per row in the drawer panel (`1` to `5`). |
| `drawer_item_size` | Size of tray icons inside the drawer panel in pixels (`8` to `64`). |
| `glyph` | Custom drawer or peek glyph. |
| `glyph_position` | Place the drawer button or peek glyph `"before"` or `"after"` the tray icons. |
| `hidden` | Tray items to hide by id/name/bus/path token. |
| `hide_passive` | Hide items whose StatusNotifierItem status is `Passive`. Set to `false` for applications that always report Passive. |
| `icon_override_blacklist` | Tray items whose original icons and attention indicators should be kept. |
| `icon_type` | Show app-provided tray icons (`default`), desktop entry icons (`desktop`), or their symbolic variants (`symbolic`). |
| `match_adjacent_spacing` | Widen inline tray icon gaps to match the visual spacing of neighboring bar widgets (adds capsule padding on top of `widget_spacing`). |
| `peek` | Show a tray glyph and reveal inline icons on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `pinned` | Tray items that always stay visible in the bar when `drawer = true`. |

## `[widget.volume]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the active/mute glyphs. |
| `custom_image_colorize` | When `true`, tint the custom image with the same color the glyph would use, including `mute_color` while muted. |
| `device` | Choose `output` for speakers or `input` for the microphone. |
| `effects_profile_glyphs` | Map EasyEffects profile names to glyph names. |
| `glyph` | Custom icon glyph for the active state. |
| `glyph_position` | Place the glyph `"before"` or `"after"` the percentage. |
| `hide_label_when_muted` | Hide the percentage while the device is muted, leaving only the mute glyph. |
| `hide_when_inactive` | *(Input only)* Hide the microphone widget while no application is capturing audio. |
| `mute_color` | Color role or hex color for the icon and label when muted. |
| `mute_glyph` | Icon glyph used when muted or at 0% volume. |
| `peek` | Show only the glyph and reveal the percentage on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | Show the volume glyph or custom image. |
| `show_label` | Show the volume percentage next to the glyph (horizontal and vertical bars). |

## `[widget.wallpaper]`

| Key | What it controls |
| --- | --- |
| `custom_image` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | Icon name or Unicode code point. |

## `[widget.weather]`

| Key | What it controls |
| --- | --- |
| `glyph_position` | Place the weather glyph `"before"` or `"after"` the text. |
| `max_length` | Maximum length for the weather text. |
| `peek` | Show only the glyph and reveal the text on hover. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `show_condition` | Show condition text like `Overcast` next to temperature, or weather glyph. |
| `show_temperature` | Show temperature text like `38°C` next to weather glyph. |

## `[widget.workspaces]`

| Key | What it controls |
| --- | --- |
| `active_pill_size` | Minimum active pill length along the bar, as a multiple of pill thickness. |
| `change_color_on_hover` | Use the theme's hover colors while the pointer hovers over a workspace. |
| `colorize_icons` | Tint the focused app icon in Focus Hint style with `shell.app_icon_color`. |
| `empty_color` | Color role or hex color for empty workspace pills. |
| `focused_color` | Color role or hex color for the focused workspace pill. |
| `focused_output_only` | Highlight the active workspace on the focused display only. |
| `hide_when_empty` | Hide workspace pills with no open windows. |
| `inactive_pill_size` | Minimum inactive pill length along the bar, as a multiple of pill thickness. |
| `label_source` | Choose workspace numbers (`id`) or names (`name`). |
| `labels_only_when_occupied` | Show labels on workspaces with open windows and on the active workspace even when empty. |
| `max_label_chars` | Maximum characters for non-numeric workspace labels, including names used as the `"id"` fallback. |
| `monitors` | Monitors whose workspaces are shown, in listed order. |
| `occupied_color` | Color role or hex color for occupied (non-focused) workspace pills. |
| `pill_scale` | Thickness of workspace indicators in the regular style. |
| `separator` | Custom text between visible workspaces. |
| `separator_color` | Color role or hex color for workspace separator text. |
| `show_icons` | Draw the focused app icon on the active pill. |
| `show_labels` | Draw text labels on workspaces. |
| `style` | Choose `regular`, `minimal` or `focus_hint`. |
| `urgent_color` | Color role or hex color for urgent workspace pills. |
