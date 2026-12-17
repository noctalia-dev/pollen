---
section: Umbriel reference
config: umbriel
order: 8
icon: palette
label: Borders and colors
---

# Window borders, colors and shadows

Umbriel reads `pollen-theme.toml` from its configuration folder. Colors you set in `config.toml` take priority. See [desktop colors](appearance.md#theme) for the palette Pollen generates.

## `[appearance]`

| Key | What it controls |
| --- | --- |
| `border_width` | Inner border width in logical pixels. |
| `corner_radius` | Radius of the whole decorated window. `0` keeps it square. |
| `drag_opacity` | Opacity while dragging a window. |
| `opaque_fullscreen` | Draw fullscreen windows over the backdrop and ignore window rule `opacity`. |
| `outer_border_width` | Outer ring width in logical pixels. |
| `prefer_no_csd` | Ask applications to leave decorations to Umbriel. The title bar is set separately. |

## `[appearance.blur]`

| Key | What it controls |
| --- | --- |
| `brightness` | Brightness multiplier from 0.0 to 2.0. |
| `client_requests` | Default for honoring client blur requests. Window rules can override it. |
| `contrast` | Contrast multiplier from 0.0 to 2.0. |
| `enabled` | Enable blur rendering. |
| `noise` | Noise overlay from 0.0 to 1.0. |
| `optimized` | Share one cached background blur across surfaces on an output. |
| `passes` | Blur passes from 0 to 8. |
| `radius` | Blur radius from 0 to 100. |
| `saturation` | Saturation multiplier from 0.0 to 2.0. |

## `[appearance.shadow]`

| Key | What it controls |
| --- | --- |
| `enabled` | Draw shadows behind tiled and floating windows. |
| `offset_x` | Horizontal offset from -200 to 200. |
| `offset_y` | Vertical offset from -200 to 200. |
| `softness` | Blur softness from 0 to 200. |

## `[colors]`

| Key | What it controls |
| --- | --- |
| `accent_primary` | Titles, key chords, and primary emphasis. |
| `accent_secondary` | Secondary emphasis and group headings. |
| `backdrop` | Fullscreen background and RGB color of the opaque emergency lock blank. |
| `background` | Background for Umbriel panels and banners. |
| `error` | Error text and confirmation borders. |
| `insert_hint` | Drop-target preview during dragging. |
| `shadow` | Window shadow color. |
| `text_muted` | Secondary help and status text. |
| `text_primary` | Primary text. |
| `warning` | Warning text and borders. |

## `[colors.border]`

| Key | What it controls |
| --- | --- |
| `focused` | Inner border of the active window. |
| `outer` | Color of the optional outer border. |
| `unfocused` | Inner border of other windows. |

## `[colors.overview]`

| Key | What it controls |
| --- | --- |
| `background_tint` | Tint over the desktop behind the overview. |
| `badge` | Shortcut badge color. |
| `workspace_background` | Background behind each workspace preview. |
