---
section: Pollen
config: pollen
order: 7
icon: book
label: Desktop icons and widgets
---

# Desktop icons and widgets

## `[desktop_icons]`

Pollen shows the contents of your XDG Desktop folder. It skips hidden files and leaves the desktop empty if the folder points to your home directory. If the icons fill the display, scroll over them to see more.

Right-click an app in the launcher and choose **Add to Desktop** to copy its `.desktop` file into this folder. The shortcut takes the first free cell on the preferred display. Pollen numbers duplicate filenames and keeps the app's display name. You can rename the copy independently of the installed app.

Click an icon to select it and see its full name. Hold **Ctrl** and click individual icons to add them to the selection or remove them. You can also drag a rectangle from empty space to select several. Click empty space to clear the selection.

Use the [keyboard shortcuts](../shortcuts.md#work-with-desktop-icons) to navigate and manage icons on the focused display. Press **Menu** or **Shift + F10** to open the selection’s menu. With nothing selected, the desktop background menu opens instead. Each menu shows the first shortcut assigned to each action.

Drag any selected icon to move the selection, even to another display. The selection snaps to the nearest free space where it fits. Turn on **Show insert hint** to preview that position while dragging.

To group icons, hold one or more icons over another icon until a preview appears, then release. Drop more icons onto the group the same way. Grouping changes only the desktop layout. All files stay in the Desktop folder.

Click a group to open it. Click an item to open it or right-click for file actions. Drag an item within the group to preview its new position. Release to save the order.

Drag an item outside the panel to put it back on the desktop. The group dissolves when one item remains. Right-click the group and choose **Ungroup** to separate all its icons.

Click the group title or pencil to rename it in place. Press **Enter** or click away to save, or press **Esc** to keep the previous name. You can also use **Rename** from the group menu or press **F2**.

Right-click empty space and choose **Arrange by Name** to sort icons once on that display, folders first. You can move them again afterwards.

Choose **Lock Icon Positions** in the same menu to prevent dragging icons between cells or displays. This also locks group names and membership and disables **Arrange by Name**. You can still select icons, drag files into apps and add new items to the desktop.

Hold **Ctrl** and scroll up or down over an icon or empty desktop space to switch between small, medium and large icons. This changes **Icon size** on all displays.

With desktop icons enabled, right-click empty space and choose **New Folder…**, **Paste** or **Paste as Link**. Pollen places the new items near the click on that display.

Use **Cut** or **Copy** on selected icons, then paste in a file manager. You can also paste local files and folders from a file manager onto the desktop.

Drag local files or folders onto the desktop and choose **Create Link Here**, **Copy Here** or **Move Here**. The available actions depend on the source app. To skip the menu, hold **Ctrl+Shift** to link, **Ctrl** to copy or **Shift** to move as you drop. Press **Esc** to cancel.

A small arrow marks a symbolic link. Opening it opens the original. If you move or rename the original, the link may stop working. **Paste as Link** leaves the original in place even after **Cut**.

If a name is taken, Pollen numbers the new copy or link. For a move, it leaves the original in place and reports the conflict. When you drag icons into another app, that app handles the drop.

Other new icons appear on your preferred display. When you drag an icon to another display, it stays there even if you change your preference. If you disconnect that display, Pollen moves its icons to an available screen and restores their positions when you reconnect it.

Right-click an icon to open it, show it in the file manager, rename it, move it to Trash or see its properties. When you select several files, right-click one of them to act on the selection. If the selection includes a virtual group, right-click acts only on the icon you clicked.

**Rename** works on one item at a time and keeps its position. For shortcuts, enter the new label without `.desktop`. Pollen updates both the label and the filename. Rename is unavailable for linked or read-only shortcuts.

**Remove from Desktop** moves only the shortcuts to Trash. Linked files and folders stay in place, and apps stay in the launcher. This action appears when every selected item is a symbolic link or a shortcut to an installed app. Other selections show **Move to Trash**.

Both actions move items to Trash immediately. If an item can't be trashed, Pollen leaves it in place and shows an error. To hide all icons without moving files, turn off **Show Desktop Icons**.

Shortcuts use the name and icon in their `.desktop` file. Double-click to launch an executable application shortcut owned by you or root. Pollen shows other shortcuts in the file manager, including any that a group or other users can edit. Double-click a regular file to open it with its default app.

Double-click a folder to open it in your default file manager. If an editor handles folders, Pollen asks the desktop file manager to open them.

Images show previews. Videos use cached thumbnails when available. If a thumbnail is missing, Pollen can use FFmpeg to extract a frame. Files without a preview keep their usual icon.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Show files and folders on the desktop. |
| `size` | string | `"medium"` | Choose `small` (32 px), `medium` (48 px) or `large` (64 px). |
| `output` | string | `""` | Preferred connector, such as `"DP-1"`, for new icons and icons you haven't moved between displays. Leave empty to select a display automatically. |
| `insert_hint` | bool | `false` | Outline where each dragged icon will land. |
| `locked` | bool | `false` | Lock icon positions on all displays. |

## Desktop widgets

Use the [desktop editor](../widgets.md) to arrange widgets, or define them by profile in your configuration file. This clock sits 32 logical pixels from the top and right edges at 3840×2160 and 16 at 1920×1080. Replace both occurrences of the example display name with your monitor’s make, model and serial number.

```toml
[desktop_widgets]
active_profile = "default"

[desktop_widgets.profile.default]
widget_order = ["clock"]

[desktop_widgets.profile.default.canvas."Acme Studio 12345"]
width = 3840
height = 2160

[desktop_widgets.profile.default.widget.clock]
type = "clock"
output = "Acme Studio 12345"
anchor = "top_right"
offset_x = 32
offset_y = 32

[desktop_widgets.profile.default.widget.clock.settings]
format = "%H:%M"
```

## `[desktop_widgets]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | Display widgets over the wallpaper. |
| `active_profile` | string | `"default"` | Profile to display on all screens. |

## `[desktop_widgets.grid]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cell_size` | int | `16` | Space between grid lines. |
| `major_interval` | int | `4` | Number of grid cells between heavier lines. |
| `visible` | bool | `true` | Show the alignment grid in the editor. |

## `[desktop_widgets.profile.<profile>]`

Use a unique, nonempty name without dots for each profile. The `default` profile starts empty. All profiles share the same grid.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `widget_order` | string array | `[]` | Widget IDs in drawing order. Unlisted widgets follow in ID order. |

## `[desktop_widgets.profile.<profile>.canvas."<output>"]`

Set `width` and `height` to the positive integer dimensions of the screen in logical pixels when you designed the layout. Use the same display name as the widget’s `output`.

Pollen scales widget sizes, contents and offsets by the smaller of the width and height ratios. Without a canvas, values use the current screen’s logical pixels until you place a widget in the editor. Changing display settings never rewrites the canvas.

## `[desktop_widgets.profile.<profile>.widget.<name>]`

Replace `<name>` with a widget ID unique to this profile. For `output`, Pollen matches the full display name without regard to ASCII letter case. If no display matches or several match, the widget stays hidden until you reconnect the display or reassign the widget. A connector name such as `DP-1` binds the widget to the port instead, even if you replace the monitor.

Choose `top_left`, `top_center`, `top_right`, `center_left`, `center`, `center_right`, `bottom_left`, `bottom_center` or `bottom_right` for `anchor`. Offsets measure inward from the chosen edge to the edge of the rotated widget. On a centered axis, positive offsets move the widget right or down from the screen center. Negative edge offsets let the widget extend up to halfway off the screen.

Changing resolution, scale or orientation adjusts the visible position without changing the saved offsets. If a widget is too large to fit, Pollen centers it on that axis and clips it.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `anchor` | enum | `"center"` | Screen position to measure offsets from. |
| `box_height` | float | `0.0` | Widget box height in logical pixels. `0.0` auto-fits the content. |
| `box_width` | float | `0.0` | Widget box width in logical pixels. `0.0` auto-fits the content. |
| `enabled` | bool | `true` | Set to `false` to temporarily hide a widget without removing it. |
| `flip_x` | bool | `false` | Mirror the widget horizontally around its center. |
| `flip_y` | bool | `false` | Mirror the widget vertically around its center. |
| `offset_x` | float | `0.0` | Horizontal offset in logical pixels. |
| `offset_y` | float | `0.0` | Vertical offset in logical pixels. |
| `output` | string |  | Full display name or connector name. Required. |
| `rotation` | float | `0.0` | Rotation in radians. |
| `type` | string | `"clock"` | Widget type (`clock`, `weather`, `media_player`, etc.). |

## `[desktop_widgets.profile.<profile>.widget.<name>.settings]`

Background options are shared. Text options depend on the widget. Add the keys for your widget type below to the same table.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background` | bool | `true` | Show a filled rounded rectangle behind the widget. |
| `background_color` | color | `"surface"` | Background fill color role or hex value. |
| `background_opacity` | float | `0.8` | Background fill opacity from `0.0` to `1.0`. |
| `background_padding` | int | `10` | Padding between content and background edge. |
| `background_radius` | int | `12` | Corner radius in logical pixels. |
| `color` | color |  | Text/glyph color role or hex value. |
| `shadow` | bool | `true` | Draw a drop shadow behind text and glyphs for readability on wallpapers. |

## `[desktop_widgets.profile.<profile>.widget.<name>.settings.font]`

For `button`, `calendar`, `clock`, `label`, `media_player`, `sysmon`, `volume` and `weather`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `family` | string | `""` | Typeface for this widget. |
| `italic` | bool | `false` | Slant this widget's text. |

## `clock`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `center_text` | bool | `true` | Center the digital time in the clock face. |
| `circle` | bool | `true` | Show the outer ring and minute marks on an analog clock. |
| `clock_style` | enum | `"digital"` | Choose an `analog` dial or a `digital` clock. |
| `format` | string | `"%H:%M"` | Digital clock format string. |
| `show_seconds` | bool | `true` | Show the second hand on an analog clock. |
| `timezone` | string | `""` | Time zone such as `Europe/Berlin`. Leave empty to follow the system. |

## `calendar`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `show_events` | bool | `true` | Show the selected day's event list beside the month grid. |
| `show_events_location` | bool | `false` | Show each event's location below its time in the event list. |
| `show_week_numbers` | bool | `false` | Show ISO week numbers beside the month grid. |

## `audio_visualizer`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bands` | int | `32` | Number of frequency bands. |
| `centered` | bool | `true` | Center bars vertically instead of aligning them to the bottom edge. |
| `color_1` | color | `"primary"` | First gradient color role or hex value. |
| `color_2` | color | `"primary"` | Second gradient color role or hex value. |
| `mirrored` | bool | `true` | Mirror the spectrum horizontally. |
| `show_wave` | bool | `false` | Render the spectrum as a smooth filled wave instead of discrete bars, with a smaller echo wave in `color_2`. |
| `show_when_idle` | bool | `true` | Keep the widget visible even when no media is playing. |

## `fancy_audio_visualizer`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bar_width` | float | `0.6` | Width of radial bars. |
| `bloom_intensity` | float | `0.5` | Glow intensity around active bars, waves, and rings. |
| `fade_when_idle` | bool | `true` | Fade the widget out when no audio is active. |
| `inner_diameter` | float | `0.7` | Diameter of the inner circular area. |
| `primary_color` | color | `"primary"` | Primary color role or hex value. |
| `ring_opacity` | float | `0.8` | Opacity multiplier for ring elements. |
| `rotation_speed` | float | `0.5` | Rotation speed for animated elements. |
| `secondary_color` | color | `"secondary"` | Secondary color role or hex value. |
| `sensitivity` | float | `1.5` | Multiplier for bar and wave response. |
| `visualization_mode` | enum | `"bars_rings"` | One of `"bars"`, `"wave"`, `"rings"`, `"bars_rings"`, `"wave_rings"`, or `"all"`. |
| `wave_thickness` | float | `1.0` | Thickness of the wave fill and edge. |

## `weather`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `forecast_days` | int | `3` | Number of days to show in the forecast, from 1 to 6. |
| `show_forecast` | bool | `false` | Show upcoming daily forecast rows below the current conditions. |

## `media_player`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `album_art_background` | bool | `false` | Fill the player card with a blurred, palette-scrimmed copy of the current album art. |
| `album_art_blur` | int | `24` | Album-art background blur radius from `0` (sharp) to `96` pixels. |
| `audio_visualizer` | bool | `false` | Show the audio visualizer wave along the bottom of the card. |
| `hide_when_no_media` | bool | `false` | Hide the widget when no MPRIS player is active. |
| `layout` | enum | `"horizontal"` | Place cover art on the left (`horizontal`) or at the top (`vertical`). |

## `button`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background` | bool | `true` | Show the button's own fill and border. |
| `color` | color | `""` | Label and glyph color role or fixed hex. |
| `command` | string | `""` | Shell command run on left click. |
| `glyph` | string | `"heart"` | Tabler glyph name shown before the label. |
| `hover_background` | color | | Optional hover color role or hex value. Leave empty to use the button style. |
| `label` | string | `""` | Button text. |
| `variant` | enum | `"default"` | Appearance of the button. |

## `sticker`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `image_path` | string | `""` | Absolute path to the image file (PNG, JPEG, WebP, SVG, or GIF). |
| `opacity` | float | `1.0` | Sticker image opacity from `0.0` to `1.0`. |

## `label`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `color` | color | `"on_surface"` | Text color role for both lines or hex value. |
| `description` | string | `""` | Body text under the title (omitted from layout when empty). |
| `opacity` | float | `1.0` | Text opacity from `0.0` to `1.0`. |
| `shadow` | bool | `true` | Drop shadow on the text. |
| `title` | string | `"Title"` | Primary heading text. |

## `volume`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `device` | enum | `"output"` | `"output"` for the default sink, `"input"` for the default source (mic). |
| `fill_color` | color | `"primary"` | Accent color for the percentage and the filled portion of the glyph. |
| `glyph` | string | `""` | Optional glyph override. |
| `scroll_step` | int | `5` | Percent change per scroll step. |
| `shadow` | bool | `true` | Drop shadow on text and the track glyph. |
| `show_device` | bool | `true` | Show the default sink/source name under the status line. |
| `track_color` | color | `"on_surface_variant"` | Dim base glyph color (shown at reduced opacity). |

## `sysmon`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `color` | color | `"primary"` | Primary color role (graph line or gauge fill) or hex value. |
| `color2` | color | `"secondary"` | Color of the second line on a graph. |
| `display` | enum | `"graph"` | `"graph"` shows a scrolling history chart. `"gauge"` shows a compact pill gauge like the bar sysmon widget. |
| `gauge_layout` | enum | `"horizontal"` | Arrange the gauge and value in a row or column. |
| `highlight_color` | color | `"error"` | Color when a reading crosses a threshold. |
| `interface` | string | `""` | Network interface to measure. Leave empty for the combined rate. |
| `label_min_width` | int | `0` | Minimum width of the value next to a gauge. Zero sizes it automatically. |
| `network_speed_compact` | bool | `false` | Use short unit suffixes such as `1.2M` instead of `1.2 MB/s` for `net_rx`/`net_tx`. |
| `network_speed_decimal_places` | int | `1` | Number of decimal places for compact `net_rx`/`net_tx` values, from `0` to `3`. |
| `network_speed_unit` | enum | `"auto"` | Unit used to display network transfer rates. |
| `show_label` | bool | `true` | Show the current value as text. |
| `stat` | enum | `"cpu_usage"` | Primary stat. |
| `stat2` | enum | `""` | Optional second reading on a graph. |
