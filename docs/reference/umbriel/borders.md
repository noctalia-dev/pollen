---
section: Umbriel
config: umbriel
order: 8
icon: palette
---

# Borders, colors and shadows

Pollen writes its [desktop colors](../pollen/appearance.md#theme) to `pollen-theme.toml` in Umbriel’s configuration folder. The Pollen session loads them by default. If you have your own `config.toml`, include the file there. Colors you set in `config.toml` take priority.

```toml
[include.optional]
files = ["pollen-theme.toml"]
```

## `[appearance]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `border_width` | int | `2` | Inner border width in logical pixels. |
| `corner_radius` | int | `12` | Radius of the whole decorated window. `0` keeps it square. |
| `corner_shape` | enum | `"smooth"` | Choose `smooth` for a gradual curve or `circular` for a quarter circle. |
| `drag_opacity` | float | `0.75` | Opacity while dragging a window. |
| `opaque_fullscreen` | bool | `true` | Draw fullscreen windows over the backdrop and ignore window rule `opacity`. |
| `outer_border_width` | int | `0` | Outer ring width in logical pixels. |
| `prefer_no_csd` | bool | `true` | Ask applications to leave decorations to Umbriel. The title bar is set separately. |

## `[appearance.blur]`

Keep `optimized` on to reuse a blurred copy of the wallpaper. Windows, bars, panels and notifications then show the wallpaper through other windows. Menus and tooltips always blur what is behind them. To blur live windows behind just one app or panel, set `blur_optimized = false` in a [window or layer rule](rules.md).

More passes spread the blur farther and cost more GPU time. A pass count or radius of 0 disables blur.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `brightness` | float | `0.9` | Brightness multiplier from 0.0 to 2.0. |
| `client_requests` | bool | `true` | Default for honoring client blur requests. Window rules can override it. |
| `contrast` | float | `0.9` | Contrast multiplier from 0.0 to 2.0. |
| `enabled` | bool | `true` | Enable blur rendering. |
| `include_title_bar` | bool | `false` | Blur the window and its translucent title bar together. Needs `optimized = false`. |
| `noise` | float | `0.02` | Noise overlay from 0.0 to 1.0. |
| `optimized` | bool | `true` | Share one cached background blur across surfaces on an output. |
| `passes` | int | `2` | Blur passes from 0 to 8. |
| `radius` | int | `5` | Blur radius from 0 to 100. |
| `saturation` | float | `1.1` | Saturation multiplier from 0.0 to 2.0. |

## `[appearance.shadow]`

Windows, bars, floating panels and popups share one shadow style. The color is `shadow` under `[colors]`. Individual desktop components can turn their shadows off, but cannot override the global off switch.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | Enable window and desktop surface shadows. |
| `offset_x` | int | `2` | Horizontal offset from -200 to 200. |
| `offset_y` | int | `2` | Vertical offset from -200 to 200. |
| `softness` | int | `10` | Blur softness from 0 to 200. |

## `[colors]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accent_primary` | color | `"#7aa3ffff"` | Titles, key chords, and primary emphasis. |
| `accent_secondary` | color | `"#f5c96bff"` | Secondary emphasis and group headings. |
| `backdrop` | color | `"#000000ff"` | Fullscreen background and RGB color of the opaque emergency lock blank. |
| `background` | color | `"#141419ff"` | Background for Umbriel panels and banners. |
| `error` | color | `"#ff6b6bff"` | Error text and confirmation borders. |
| `insert_hint` | color | `"#7fc8ff80"` | Drop-target preview during dragging. |
| `shadow` | color | `"#0000007f"` | Shared shadow color. The last two hex digits control opacity (`00` transparent, `ff` opaque). |
| `text_muted` | color | `"#8a8a92ff"` | Secondary help and status text. |
| `text_primary` | color | `"#e8e8eaff"` | Primary text. |
| `warning` | color | `"#f5c96bff"` | Warning text and borders. |

## `[colors.border]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `focused` | color | `"#7aa3ffff"` | Inner border of the active window. |
| `outer` | color | `"#1a1a1fff"` | Color of the optional outer border. |
| `unfocused` | color | `"#292933ff"` | Inner border of other windows. |

## `[colors.overview]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_tint` | color | `"#10101430"` | Tint over the desktop behind the overview. |
| `badge` | color | `"#7aa3ffff"` | Shortcut badge color. |
| `shadow` | color |  | Shadow around workspace previews. Follows `shadow` under `[colors]` when unset. |
| `workspace_background` | color | `"#00000044"` | Background behind each workspace preview. |
