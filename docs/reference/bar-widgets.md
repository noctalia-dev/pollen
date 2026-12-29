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
| `max_length` | float | `200.0` | Maximum widget length in pixels. |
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
| `format` | string | `"%a %d %b · %H:%M"` | Date and time pattern. Use `%H:%M` or `%I:%M %p` for time only. |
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
| `glyph` | string | `"adjustments-horizontal"` | Icon name or Unicode code point. |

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

## `[widget.dock]`

Add `dock` to a [bar](bars.md#default-layout) to show favorites and running apps. To reuse pins from `[dock]` or `[widget.taskbar]`, copy the IDs by hand and replace `taskbar` in any widget lists with `dock`. Pollen does not convert old settings or overrides.

```toml
[widget.dock]
pinned = ["firefox", "org.gnome.Calculator"]
group_by_workspace = true
workspace_label = "number"
workspace_label_badge = true
workspace_label_placement = "corner"
workspace_group_capsule = false
```

Use installed desktop filenames without `.desktop`. The [launcher](panels.md#shell-launcher) has its own pins. Pinning or dragging a favorite saves an [override](README.md#which-file-wins) for this widget.

By default, a favorite also represents its open windows. With individual windows or workspace groups, favorites appear first and the windows still appear after them. Counts, clicks and **Close All** apply only to the windows represented by that icon.

**Apps**

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `pinned` | string array | `[]` | Desktop entry IDs in display order. Missing apps can still be moved or unpinned. |
| `show_running` | bool | `true` | Turn off to show only favorites, with their running indicators. |
| `combine_by_app` | bool | `true` | Show one icon per app instead of one per window, within each group if grouped. |
| `show_instance_count` | bool | `true` | Show a badge when an icon represents several windows. |
| `show_window_title` | bool | `false` | Show titles where space allows on horizontal bars without workspace groups. |
| `live_window_previews` | bool | `true` | Show live thumbnails on hover. Click a window to focus or restore it, or use its close button. |
| `preview_size` | enum | `"medium"` | Size of live window previews. Choose `small`, `medium` or `large`. |

**Scope**

These filters also apply to favorites. If no matching window is in scope, clicking an installed favorite launches the app.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `show_all_outputs` | bool | `false` | Include windows from other displays. |
| `only_active_workspace` | bool | `false` | Include only the active workspace on each selected display. |
| `hidden_workspaces` | string array | `[]` | Exclude named workspaces and their windows unless active. |

**Workspaces**

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `group_by_workspace` | bool | `false` | Group running windows by workspace and display. |
| `hide_empty_workspaces` | bool | `true` | Hide empty groups except the active workspace. |
| `workspace_group_content` | enum | `"icons"` | Show `icons`, a window `count` or `dots` for windows, not apps. |
| `workspace_group_capsule` | bool | `true` | Draw a background and outline around each workspace group. |
| `workspace_label` | enum | `"name"` | Show the workspace `name`, its position `number` on the display, its stable `id` or `none`. Labels include a display number when showing all displays. |
| `workspace_label_badge` | bool | `false` | Put the label in a colored box instead of showing plain text. |
| `workspace_label_placement` | enum | `"inside"` | Place the label `inside` the group, at its leading `corner` or `centered` on its leading edge. |

**Appearance**

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `appearance` | enum | `"auto"` | `auto` uses `magnified` at 48 logical pixels of usable thickness or more and `compact` below. Set either style directly to override it. |
| `magnification_scale` | float | `1.45` | Peak icon size on hover in magnified mode, from `1.0` (100%) to `2.0` (200%). |
| `icon_shadow` | bool | `true` | Draw shadows behind magnified icons. |
| `prefer_symbolic_icons` | bool | `false` | Prefer symbolic icons when available. |
| `colorize_icons` | bool | `false` | Tint application icons with `shell.app_icon_color`. |

### Dock gestures

Click to focus a window, minimize a focused window or cycle through several. Middle-click closes one window. Right-click for window and app actions. These three clicks on icons are reserved. Middle-click a workspace label or a gap between icons to open the dock’s settings, or [assign another action](bars.md#widget-name-actions).

Scrolling steps through running items or, in grouped mode, workspaces, without wrapping. Use `dock-cycle previous` and `dock-cycle next` in this widget’s [gesture settings](bars.md#widget-name-actions) to choose the directions.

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
| `art_size` | float | `16.0` | Artwork size in pixels before scale. The cover follows the widget background radius and interface rounding. |
| `artist_first` | bool | `false` | Place the artist before the title on horizontal bars. |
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
| `show_label` | bool | `false` | Show the SSID or interface name next to the glyph. |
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
| `hide_inactive` | bool | `true` | Hide idle icons, and hide the whole widget when nothing is being captured. |
| `icon_spacing` | int | `4` | Spacing between the indicator icons in pixels (0 to 48). |
| `inactive_color` | color | `"outline_variant"` | Color role (or fixed hex) for an idle icon (when `hide_inactive` is off). |

## `[widget.instant_replay]`

Add `"instant_replay"` to a bar section to [save recent clips](../screenshots.md#save-an-instant-replay). Click to start buffering, then click the save icon for each clip. The square button stops buffering. The widget reserves left-click for these two actions.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `hide_inactive` | bool | `false` | Show the widget only while instant replay is active. |

## `[widget.screen_recorder]`

Add `"screen_recorder"` to a bar section to [record your screen](../screenshots.md#record-your-screen). Left-click starts or stops recording (`recording-toggle`). Right-click pauses or resumes (`recording-pause-toggle`). The timer excludes paused time.

Middle-click to edit the recorder’s [widget settings](bars.md#widget-name). Choose the recording folder, microphone and codecs in [screen recording settings](activity.md#shell-recording).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `hide_inactive` | bool | `false` | Hide the widget between recordings. Pausing keeps the widget visible. |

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
| `match_adjacent_spacing` | bool | `false` | Widen inline tray icon gaps to match neighboring widgets by adding background padding to `widget_spacing`. |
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
| `show_label` | bool | `false` | Show the volume percentage next to the glyph (horizontal and vertical bars). |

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

## `[widget.workspace_layout]`

Click to open the layout panel or scroll to cycle layouts on the focused workspace. You can also open the panel with `pollen-msg panel-toggle workspace-layout`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `show_layout_name` | bool | `false` | Show the layout name on horizontal bars. An active submap always takes its place. |
| `show_workspace_name` | bool | `false` | Show the focused workspace name on horizontal bars. |

## `[widget.workspaces]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active_pill_size` | float | `2.2` | Minimum active pill length along the bar, as a multiple of pill thickness. |
| `change_color_on_hover` | bool | `true` | Highlight the workspace under the pointer. |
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
