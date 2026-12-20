---
section: Pollen
config: pollen
order: 6
icon: book
label: Bar widget keys
---

# Bar widget settings by type

A bar can refer to a built-in widget by its type. For two clocks, give each a name such as `[widget.local]` and `[widget.away]` and set `type = "clock"` in both. See [shared widget settings](bars.md#widget-name) for size, labels and click actions.

## `[widget.active_window]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `colorize_icons` | bool | `false` | Tint the application icon with `shell.app_icon_color`. |
| `display` | enum | `"icon_and_text"` | Choose an icon, a label or both for a horizontal bar. |
| `empty_label` | string | `""` | Text for the widget when there is no active window. |
| `icon_size` | int | `16` | Icon size in pixels. |
| `max_length` | float | `260.0` | Maximum widget length in pixels. |
| `min_length` | float | `80.0` | Minimum widget length in pixels. |
| `show_empty_label` | bool | `false` | When enabled, show "No active window" instead of hiding the widget when no window is focused. |
| `title_scroll` | enum | `"none"` | When to scroll long window titles. Choose `none`, `always` or `on_hover`. |

## `[widget.audio_visualizer]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bands` | int | `16` | Number of spectrum bands. |
| `centered` | bool | `true` | Center bars on the cross axis instead of aligning them to the edge. |
| `color_1` | color | `"primary"` | First gradient color role or hex value. |
| `color_2` | color | `"primary"` | Second gradient color role or hex value. |
| `mirrored` | bool | `true` | Mirror the spectrum around the center line. |
| `show_wave` | bool | `false` | Render the spectrum as a smooth filled wave instead of discrete bars, with a smaller echo wave in `color_2`. |
| `show_when_idle` | bool | `false` | Keep the widget visible even when no media is playing. |
| `width` | int | `56` | Widget width in screen pixels. |

## `[widget.battery]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `device` | string | `"auto"` | UPower device selector. |
| `display_mode` | enum | `"glyph"` | `"none"` hides the icon, `"glyph"` shows a glyph icon, and `"graphic"` draws a rectangular battery shape with an animated fill level. |
| `glyph_position` | enum | `"before"` | Place the glyph `"before"` or `"after"` the label. |
| `hide_when_full` | bool | `false` | Hide the widget when fully charged. |
| `hide_when_plugged` | bool | `false` | Hide the widget while connected to AC power. |
| `label_content` | enum | `"percent"` | Show the battery percentage, remaining time or power draw. |
| `peek` | bool | `false` | Show only the glyph and reveal the label on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_label` | bool | `true` | Show the label next to the glyph. |
| `warning_color` | color | `"error"` | Color applied when charge is at or below the matching global/per-device `[battery]` warning threshold. |

## `[widget.bluetooth]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `glyph_position` | enum | `"before"` | Place the icon `"before"` or `"after"` the device name. |
| `hide_when_adapter_off` | bool | `false` | Hide the widget when the adapter is powered off. |
| `hide_when_no_connected_device` | bool | `false` | Hide the widget when no Bluetooth device is connected. |
| `peek` | bool | `false` | Show only the icon and reveal the device name on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_label` | bool | `false` | Show the connected device name next to the icon. |

## `[widget.brightness]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `glyph_position` | enum | `"before"` | Place the glyph `"before"` or `"after"` the percentage. |
| `peek` | bool | `false` | Show only the glyph and reveal the percentage on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | bool | `true` | Show the brightness glyph. |
| `show_label` | bool | `true` | Show the brightness percentage next to the glyph (horizontal and vertical bars). |
| `show_when_unavailable` | bool | `false` | Keep the widget visible with a subdued glyph when this monitor has no brightness control. |

## `[widget.clipboard]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"clipboard"` | Icon name or Unicode code point. |

## `[widget.clock]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `format` | string | `"{:%H:%M}"` | Time pattern, for example `%H:%M` or `%I:%M %p`. |
| `timezone` | string | `""` | Time zone such as `Europe/Berlin`. Leave empty to follow the system. |
| `tooltip_format` | string | `""` | Optional format shown when mouse is hovered over the clock widget. |
| `vertical_format` | string | `""` | Format used when the bar is vertical. |

## `[widget.color_picker]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"color-picker"` | Icon name or Unicode code point. |

## `[widget.control-center]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget Color setting (same as the glyph fallback). |
| `glyph` | string | `"noctalia"` | Icon name or Unicode code point. |

## `[widget.custom_button]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"heart"` | Icon name or Unicode code point. |
| `glyph_position` | enum | `"before"` | Place the glyph or image `"before"` or `"after"` the label. |
| `label` | string | `""` | Optional text label shown next to the glyph or image. |
| `peek` | bool | `false` | Show only the glyph or image and reveal the label on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `tooltip` | string | `""` | Optional hover tooltip. |

## `[widget.keyboard_layout]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget glyph color. |
| `display` | enum | `"short"` | `"short"` = compact code. `"full"` = full layout name. |
| `glyph` | string | `"keyboard"` | Icon name or Unicode code point. |
| `glyph_position` | enum | `"before"` | Place the glyph `"before"` or `"after"` the label. |
| `hide_when_single_layout` | bool | `false` | Hide the widget unless more than one keyboard layout is configured. |
| `peek` | bool | `false` | Show only the glyph and reveal the label on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | bool | `true` | Show the keyboard glyph or custom image. |
| `show_label` | bool | `true` | Show the layout text label next to the keyboard glyph. |

## `[widget.launcher]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget Color setting (same as the glyph fallback). |
| `glyph` | string | `"search"` | Icon name or Unicode code point. |

## `[widget.lock_keys]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `display` | enum | `"short"` | `"short"` (`C N S`) or `"full"` (`Caps Num Scroll`). |
| `hide_when_off` | bool | `false` | Hide each indicator when it is off. |
| `show_caps_lock` | bool | `true` | Show the Caps Lock indicator. |
| `show_num_lock` | bool | `true` | Show the Num Lock indicator. |
| `show_scroll_lock` | bool | `false` | Show the Scroll Lock indicator. |

## `[widget.media]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `album_art_only` | bool | `false` | Only show the cover art on horizontal bars. |
| `art_size` | float | `16.0` | Artwork size in pixels before scale. |
| `artist_first` | bool | `false` | Place the artist before the title on horizontal bars. |
| `circular_album_art` | bool | `false` | Draw the album artwork as a full circle instead of using the bar capsule radius (hidden when `hide_album_art` is enabled). |
| `glyph_position` | enum | `"before"` | Place artwork or the media glyph `"before"` or `"after"` the track text. |
| `hide_album_art` | bool | `false` | Hide the album artwork (horizontal bars). |
| `hide_artist` | bool | `false` | Only show the track title on horizontal bars. |
| `hide_when_idle` | bool | `false` | Hide the widget while the active MPRIS player is paused or stopped. |
| `hide_when_no_media` | bool | `false` | Hide the widget when no MPRIS player is active. |
| `max_length` | float | `220.0` | Maximum widget length in pixels (hidden when `album_art_only` is enabled). |
| `min_length` | float | `80.0` | Minimum widget length in pixels (hidden when `album_art_only` is enabled). |
| `peek` | bool | `false` | Reveal track text on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `rotate_album_art` | bool | `false` | Rotate the album artwork while media is playing (hidden when `hide_album_art` is enabled). |
| `title_scroll` | enum | `"none"` | When to scroll long track titles. Choose `none`, `always`, `on_hover` or `while_playing`. |

## `[widget.network]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `glyph_position` | enum | `"before"` | Place the glyph `"before"` or `"after"` its label. |
| `peek` | bool | `false` | Show only status glyphs and reveal the enabled labels on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_label` | bool | `true` | Show the SSID or interface name next to the glyph. |
| `show_vpn_label` | bool | `false` | Show the VPN name when `vpn_status` is `"replace"` or `"both"` and labels are enabled. |
| `vpn_status` | enum | `"replace"` | Use `replace` for a shield, `both` for both icons or `hidden` for no VPN indicator. |

## `[widget.notifications]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `hide_when_no_unread` | bool | `false` | Hide the widget when there are no unread notifications. |

## `[widget.privacy]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active_color` | color | `"primary"` | Color role (or fixed hex) for an icon while that device is in use. |
| `hide_inactive` | bool | `false` | Hide idle icons, and hide the whole widget when nothing is being captured. |
| `icon_spacing` | int | `4` | Spacing between the indicator icons in pixels (0 to 48). |
| `inactive_color` | color | `"outline_variant"` | Color role (or fixed hex) for an idle icon (when `hide_inactive` is off). |

## `[widget.screenshot]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"screenshot"` | Icon name or Unicode code point. |

## `[widget.session]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"shutdown"` | Icon name or Unicode code point. |

## `[widget.settings]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"settings"` | Icon name or Unicode code point. |

## `[widget.spacer]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `expand` | bool | `false` | Grow into an equal share of the lane's free space. |
| `interactive` | bool | `false` | Let the widget respond to pointer actions and show hover information. |
| `length` | int | `20` | Spacer length in screen pixels. |

## `[widget.sysmon]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the same dynamic color the glyph would use. |
| `custom_label` | string | `""` | Custom text displayed beside the stat glyph or custom image. |
| `glyph` | string |  | Icon name or Unicode code point starting with `U+` or `0x`. |
| `glyph_position` | enum | `"before"` | Place the glyph or custom image and custom label group before or after the value or visualization. |
| `highlight_color` | color | `"error"` | Color role (or fixed hex) the value tints toward as the stat rises past its activity/critical thresholds. |
| `interface` | string | `""` | Network interface to measure. Leave empty for the combined rate. |
| `label_min_width` | int | `0` | Minimum width of the value next to a gauge. Zero sizes it automatically. |
| `label_show_units` | bool | `true` | Include units such as `%`, `GiB`, or `°C` in the text value. |
| `network_speed_compact` | bool | `false` | Use short unit suffixes such as `1.2M` instead of `1.2 MB/s` for `net_rx`/`net_tx`. |
| `network_speed_decimal_places` | int | `1` | Number of decimal places for compact `net_rx`/`net_tx` values, from `0` to `3`. |
| `network_speed_unit` | enum | `"auto"` | Unit used to display network transfer rates. |
| `path` | string | `"/"` | Mount path for `disk_used_pct`, `disk_used`, `disk_free_pct`, or `disk_free` (ignored otherwise). |
| `peek` | bool | `false` | Show only the glyph group and reveal the visualization and value on hover, on the side set by `glyph_position`. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_cpu_cores` | bool | `false` | Show one CPU usage gauge per logical core. |
| `show_glyph` | bool | `true` | Show the stat glyph or custom image. |
| `show_value` | bool | `true` | Show the current text value. |
| `stat` | enum | `"cpu_usage"` | Which stat to display. |
| `visualization` | enum | `"gauge"` | Choose a `gauge`, a `graph` or `none`. |

## `[widget.taskbar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active_indicator_color` | color | `"primary"` | Color of the active window indicator (dot, title underline, or focused dot in `dots` mode). |
| `active_opacity` | float | `1.0` | Opacity of the icon for the active (focused) window. |
| `colorize_icons` | bool | `false` | Tint regular application icons with `shell.app_icon_color`. |
| `empty_color` | color | `"secondary"` | Workspace disc fill when empty (shown at reduced opacity). |
| `focused_color` | color | `"primary"` | Workspace disc fill when active (same roles as the workspaces widget). |
| `focused_output_only` | bool | `false` | Highlight the active workspace on the focused display only. |
| `group_by_workspace` | bool | `false` | Group icons into workspace capsules when per-window workspace assignment is available. |
| `group_single_icon_per_app` | bool | `false` | Combine windows from the same app into one icon per workspace. |
| `hidden_workspaces` | string array | `[]` | Workspace names whose windows, and capsules when `group_by_workspace` is on, are left out of the taskbar. |
| `hide_empty_workspaces` | bool | `false` | When `group_by_workspace` is on, do not show capsules for workspaces that have no windows in the taskbar list. |
| `icon_scale` | float | `1.0` | Scale taskbar application icons relative to their default size. |
| `inactive_opacity` | float | `1.0` | Opacity of icons for inactive (unfocused) windows. |
| `item_spacing` | int | `4` | Space between taskbar items in logical pixels when workspace grouping is off. |
| `label_source` | enum | `"name"` | Use names or numbers as workspace labels. |
| `minimal` | bool | `false` | With workspace grouping and labels enabled, draw text-only labels without colored disc backgrounds. |
| `occupied_color` | color | `"secondary"` | Workspace disc fill when occupied. |
| `only_active_workspace` | bool | `false` | Show only windows on the active workspace for each relevant monitor. |
| `pinned` | string array | `[]` | Desktop entry IDs to keep on the flat taskbar when not running. |
| `pinned_opacity` | float | `0.5` | Opacity multiplier for pinned apps that are not running. |
| `prefer_symbolic_icons` | bool | `false` | Prefer `-symbolic` application icons from the active icon theme and fall back to regular icons. |
| `show_active_indicator` | bool | `true` | Show a small dot below the active window icon in the taskbar. |
| `show_all_outputs` | bool | `false` | Include windows from all monitors. |
| `show_running` | bool | `true` | Show running windows that are not in `pinned`. |
| `show_window_title` | bool | `false` | Show each window title next to its icon on horizontal bars. |
| `show_workspace_label` | bool | `true` | When `group_by_workspace` is on, show the workspace tag pill on each capsule. |
| `taskbar_max_width` | int | `8192` | Maximum width of the taskbar in pixels. |
| `urgent_color` | color | `"error"` | Workspace disc fill when urgent. |
| `window_title_max_width` | int | `100` | Maximum width of each window title in pixels when titles are enabled. |
| `workspace_group_active_border_color` | color | `"primary"` | Border color of the active workspace group. |
| `workspace_group_capsule` | bool | `true` | Draw the background/border capsule around each workspace group. |
| `workspace_group_content` | enum | `"icons"` | Show app `icons`, a window `count` or a row of `dots` for each workspace. |
| `workspace_group_inactive_border_color` | color | `"outline_variant"` | Border color of inactive workspace groups. |
| `workspace_label_placement` | enum | `"corner"` | Where to put labels when grouping apps by workspace. |

## `[widget.text]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `text` | string | `""` | Text shown on the bar. |

## `[widget.tray]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `colorize_icons` | bool | `false` | Tint application icons in the bar and drawer with `shell.app_icon_color`. |
| `detached_panel` | bool | `false` | Open the drawer as a floating panel instead of anchoring it to the bar edge. |
| `drawer` | bool | `false` | Replace inline tray icons with a tray button that opens a tray drawer panel. |
| `drawer_background_opacity` | float |  | Background opacity of the floating drawer panel when `detached_panel = true` (`0.0` to `1.0`). |
| `drawer_columns` | int | `3` | Number of tray icons per row in the drawer panel (`1` to `5`). |
| `drawer_item_size` | float | `16.0` | Size of tray icons inside the drawer panel in pixels (`8` to `64`). |
| `glyph` | string |  | Custom drawer or peek glyph. |
| `glyph_position` | enum | `"before"` | Place the drawer button or peek glyph `"before"` or `"after"` the tray icons. |
| `hidden` | string array | `[]` | Tray items to hide by id/name/bus/path token. |
| `hide_passive` | bool | `true` | Hide items whose StatusNotifierItem status is `Passive`. Set to `false` for applications that always report Passive. |
| `icon_override_blacklist` | string array | `[]` | Tray items whose original icons and attention indicators should be kept. |
| `icon_type` | enum | `"default"` | Keep the app's status icon (`default`) or prefer its desktop entry icon (`desktop`) or symbolic variant (`symbolic`). If the preferred icon is missing, the tray uses the app's status icon. |
| `match_adjacent_spacing` | bool | `false` | Widen inline tray icon gaps to match the visual spacing of neighboring bar widgets (adds capsule padding on top of `widget_spacing`). |
| `peek` | bool | `false` | Show a tray glyph and reveal inline icons on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `pinned` | string array | `[]` | Tray items that always stay visible in the bar when `drawer = true`. |

## `[widget.volume]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the active/mute glyphs. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the same color the glyph would use, including `mute_color` while muted. |
| `device` | enum | `"output"` | Choose `output` for speakers or `input` for the microphone. |
| `effects_profile_glyphs` | map | `{}` | Map EasyEffects profile names to glyph names. |
| `glyph` | string |  | Custom icon glyph for the active state. |
| `glyph_position` | enum | `"before"` | Place the glyph `"before"` or `"after"` the percentage. |
| `hide_label_when_muted` | bool | `false` | Hide the percentage while the device is muted, leaving only the mute glyph. |
| `hide_when_inactive` | bool | `false` | *(Input only)* Hide the microphone widget while no application is capturing audio. |
| `mute_color` | color | `"error"` | Color role or hex color for the icon and label when muted. |
| `mute_glyph` | string |  | Icon glyph used when muted or at 0% volume. |
| `peek` | bool | `false` | Show only the glyph and reveal the percentage on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_glyph` | bool | `true` | Show the volume glyph or custom image. |
| `show_label` | bool | `true` | Show the volume percentage next to the glyph (horizontal and vertical bars). |

## `[widget.wallpaper]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `custom_image` | string | `""` | Path to a custom image displayed instead of the glyph. |
| `custom_image_colorize` | bool | `false` | When `true`, tint the custom image with the widget icon color. |
| `glyph` | string | `"wallpaper-selector"` | Icon name or Unicode code point. |

## `[widget.weather]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `glyph_position` | enum | `"before"` | Place the weather glyph `"before"` or `"after"` the text. |
| `max_length` | int | `160` | Maximum length for the weather text. |
| `peek` | bool | `false` | Show only the glyph and reveal the text on hover. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `show_condition` | bool | `true` | Show condition text like `Overcast` next to temperature, or weather glyph. |
| `show_temperature` | bool | `true` | Show temperature text like `38°C` next to weather glyph. |

## `[widget.workspaces]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active_pill_size` | float | `2.2` | Minimum active pill length along the bar, as a multiple of pill thickness. |
| `change_color_on_hover` | bool | `true` | Use the theme's hover colors while the pointer hovers over a workspace. |
| `colorize_icons` | bool | `false` | Tint the focused app icon in Focus Hint style with `shell.app_icon_color`. |
| `empty_color` | color | `"secondary"` | Color role or hex color for empty workspace pills. |
| `focused_color` | color | `"primary"` | Color role or hex color for the focused workspace pill. |
| `focused_output_only` | bool | `false` | Highlight the active workspace on the focused display only. |
| `hide_when_empty` | bool | `false` | Hide workspace pills with no open windows. |
| `inactive_pill_size` | float | `1.0` | Minimum inactive pill length along the bar, as a multiple of pill thickness. |
| `label_source` | enum | `"id"` | Choose workspace numbers (`id`) or names (`name`). |
| `labels_only_when_occupied` | bool | `false` | Show labels on workspaces with open windows and on the active workspace even when empty. |
| `max_label_chars` | int | `1` | Maximum characters for non-numeric workspace labels, including names used as the `"id"` fallback. |
| `monitors` | string array | `[]` | Monitors whose workspaces are shown, in listed order. |
| `occupied_color` | color | `"secondary"` | Color role or hex color for occupied (non-focused) workspace pills. |
| `pill_scale` | float | `1.0` | Thickness of workspace indicators in the regular style. |
| `separator` | string | `""` | Custom text between visible workspaces. |
| `separator_color` | color | `"on_surface"` | Color role or hex color for workspace separator text. |
| `show_icons` | bool | `true` | Draw the focused app icon on the active pill. |
| `show_labels` | bool | `true` | Draw text labels on workspaces. |
| `style` | enum | `"regular"` | Choose `regular`, `minimal` or `focus_hint`. |
| `urgent_color` | color | `"error"` | Color role or hex color for urgent workspace pills. |
