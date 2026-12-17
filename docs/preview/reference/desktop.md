---
section: Pollen reference
config: pollen
order: 7
icon: book
label: Desktop widget keys
---

# Desktop widget settings by type

Replace `<name>` with a widget ID. Put the options for that type in `[desktop_widgets.widget.<name>.settings]`. The [desktop editor](../widgets.md) can position and size widgets for you.

## `[desktop_widgets]`

| Key | What it controls |
| --- | --- |
| `enabled` | Display widgets over the wallpaper. |
| `schema_version` | Format version used to read widget positions. |
| `widget_order` | Widget names in drawing order. |

## `[desktop_widgets.grid]`

| Key | What it controls |
| --- | --- |
| `cell_size` | Space between grid lines. |
| `major_interval` | Number of grid cells between heavier lines. |
| `visible` | Show the alignment grid in the editor. |

## `[desktop_widgets.widget.<name>]`

| Key | What it controls |
| --- | --- |
| `box_height` | Widget box height in logical pixels. `0.0` auto-fits the content. |
| `box_width` | Widget box width in logical pixels. `0.0` auto-fits the content. |
| `cx` | Horizontal coordinate of the widget center. |
| `cy` | Vertical coordinate of the widget center. |
| `enabled` | Set to `false` to temporarily hide a widget without removing it. |
| `flip_x` | Mirror the widget horizontally around its center. |
| `flip_y` | Mirror the widget vertically around its center. |
| `output` | Display connector name, for example `DP-1`. |
| `rotation` | Rotation in radians. |
| `type` | Widget type (`clock`, `weather`, `media_player`, etc.). |

## `[desktop_widgets.widget.<name>.settings]`

Background options are shared. Text options depend on the widget. Add the keys for your widget type below to the same table.

| Key | What it controls |
| --- | --- |
| `background` | Show a filled rounded rectangle behind the widget. |
| `background_color` | Background fill color role or hex value. |
| `background_opacity` | Background fill opacity from `0.0` to `1.0`. |
| `background_padding` | Padding between content and background edge. |
| `background_radius` | Corner radius in logical pixels. |
| `color` | Text/glyph color role or hex value. |
| `font_family` | Typeface for this widget. |
| `shadow` | Draw a drop shadow behind text and glyphs for readability on wallpapers. |

## `clock`

| Key | What it controls |
| --- | --- |
| `center_text` | Center the digital time in the clock face. |
| `circle` | Show the outer ring and minute marks on an analog clock. |
| `clock_style` | Choose an `analog` dial or a `digital` clock. |
| `format` | Digital clock format string. |
| `show_seconds` | Show the second hand on an analog clock. |
| `timezone` | Time zone such as `Europe/Berlin`. Leave empty to follow the system. |

## `calendar`

| Key | What it controls |
| --- | --- |
| `font_family` | Typeface for calendar text. |
| `show_events` | Show the selected day's event list beside the month grid. |
| `show_events_location` | Show each event's location below its time in the event list. |
| `show_week_numbers` | Show ISO week numbers beside the month grid. |

## `audio_visualizer`

| Key | What it controls |
| --- | --- |
| `bands` | Number of frequency bands. |
| `centered` | Center bars vertically instead of aligning them to the bottom edge. |
| `color_1` | First gradient color role or hex value. |
| `color_2` | Second gradient color role or hex value. |
| `mirrored` | Mirror the spectrum horizontally. |
| `show_wave` | Render the spectrum as a smooth filled wave instead of discrete bars, with a smaller echo wave in `color_2`. |
| `show_when_idle` | Keep the widget visible even when no media is playing. |

## `fancy_audio_visualizer`

| Key | What it controls |
| --- | --- |
| `bar_width` | Width of radial bars. |
| `bloom_intensity` | Glow intensity around active bars, waves, and rings. |
| `fade_when_idle` | Fade the widget out when no audio is active. |
| `inner_diameter` | Diameter of the inner circular area. |
| `primary_color` | Primary color role or hex value. |
| `ring_opacity` | Opacity multiplier for ring elements. |
| `rotation_speed` | Rotation speed for animated elements. |
| `secondary_color` | Secondary color role or hex value. |
| `sensitivity` | Multiplier for bar and wave response. |
| `visualization_mode` | One of `"bars"`, `"wave"`, `"rings"`, `"bars_rings"`, `"wave_rings"`, or `"all"`. |
| `wave_thickness` | Thickness of the wave fill and edge. |

## `weather`

| Key | What it controls |
| --- | --- |
| `forecast_days` | Number of days to show in the forecast, from 1 to 6. |
| `show_forecast` | Show upcoming daily forecast rows below the current conditions. |

## `media_player`

| Key | What it controls |
| --- | --- |
| `album_art_background` | Fill the player card with a blurred, palette-scrimmed copy of the current album art. |
| `album_art_blur` | Album-art background blur radius from `0` (sharp) to `96` pixels. |
| `audio_visualizer` | Show a subtle PipeWire spectrum behind the metadata and playback controls. |
| `hide_when_no_media` | Hide the widget when no MPRIS player is active. |
| `layout` | Place cover art on the left (`horizontal`) or at the top (`vertical`). |

## `button`

| Key | What it controls |
| --- | --- |
| `background` | Show the button's own fill and border. |
| `color` | Label and glyph color role or fixed hex. |
| `command` | Shell command run on left click. |
| `glyph` | Tabler glyph name shown before the label. |
| `hover_background` | Background color role on hover or hex value. |
| `label` | Button text. |
| `variant` | Appearance of the button. |

## `sticker`

| Key | What it controls |
| --- | --- |
| `image_path` | Absolute path to the image file (PNG, JPEG, WebP, SVG, or GIF). |
| `opacity` | Sticker image opacity from `0.0` to `1.0`. |

## `label`

| Key | What it controls |
| --- | --- |
| `color` | Text color role for both lines or hex value. |
| `description` | Body text under the title (omitted from layout when empty). |
| `opacity` | Text opacity from `0.0` to `1.0`. |
| `shadow` | Drop shadow on the text. |
| `title` | Primary heading text. |

## `volume`

| Key | What it controls |
| --- | --- |
| `device` | `"output"` for the default sink, `"input"` for the default source (mic). |
| `fill_color` | Accent color for the percentage and the filled portion of the glyph. |
| `glyph` | Optional glyph override. |
| `scroll_step` | Percent change per scroll step. |
| `shadow` | Drop shadow on text and the track glyph. |
| `show_device` | Show the default sink/source name under the status line. |
| `track_color` | Dim base glyph color (shown at reduced opacity). |

## `sysmon`

| Key | What it controls |
| --- | --- |
| `color` | Primary color role (graph line or gauge fill) or hex value. |
| `color2` | Color of the second line on a graph. |
| `display` | `"graph"` shows a scrolling history chart. `"gauge"` shows a compact pill gauge like the bar sysmon widget. |
| `gauge_layout` | Arrange the gauge and value in a row or column. |
| `highlight_color` | Color when a reading crosses a threshold. |
| `interface` | Network interface to measure. Leave empty for the combined rate. |
| `label_min_width` | Minimum width of the value next to a gauge. Zero sizes it automatically. |
| `network_speed_compact` | Use short unit suffixes such as `1.2M` instead of `1.2 MB/s` for `net_rx`/`net_tx`. |
| `network_speed_decimal_places` | Number of decimal places for compact `net_rx`/`net_tx` values, from `0` to `3`. |
| `network_speed_unit` | Unit used to display network transfer rates. |
| `show_label` | Show the current value as text. |
| `stat` | Primary stat. |
| `stat2` | Optional second reading on a graph. |
