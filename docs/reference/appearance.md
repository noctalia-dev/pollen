---
section: Pollen
config: pollen
order: 4
icon: book
label: Wallpaper and colors
---

# Wallpaper, colors and templates

Start with the [wallpaper picker](../wallpaper.md) or [choose a palette](../colors.md). A favorite picture can override your usual palette while it is active.

## `[wallpaper]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `directory` | string | `""` | Folder browsed by the picker, launcher provider, and rotation. |
| `directory_dark` | string | `""` | Folder used when the theme mode is Dark. |
| `directory_light` | string | `""` | Folder used when the theme mode is Light. |
| `edge_smoothness` | float | `0.3` | Softness of effect edges, `0.0` to `1.0`. |
| `enabled` | bool | `true` | Draw wallpapers. |
| `fill_color` | color | `""` | Color behind image wallpapers and in uncovered areas for `center` and `fit`. |
| `fill_mode` | enum | `"crop"` | How to frame a picture. Choose `center`, `crop`, `fit`, `stretch`, `repeat` or `span`. |
| `per_monitor_directories` | bool | `false` | Enable `[wallpaper.monitor.<name>]` directory overrides. |
| `sync_transitions` | bool | `true` | All monitors use the same effect and parameters per change. |
| `transition` | enum array | `["fade", "wipe", "disc", "stripes", "zoom", "honeycomb", "vortex", "pixel", "diamond", "golden", "melt", "crt"]` | Set of effects to choose from when changing the background. |
| `transition_duration` | float | `1500.0` | Transition length in milliseconds. |
| `transition_on_startup` | bool | `false` | Fade in the first wallpaper from black at startup. |

## `[wallpaper.default]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `path` | string |  | Initial image for every display. |

## `[wallpaper.automation]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Pick a wallpaper at startup, then every interval, applied to all outputs in sync. |
| `interval_seconds` | int | `1800` | Seconds between changes. |
| `order` | enum | `"random"` | Pick images at random or cycle through them alphabetically. |
| `pause_on_fullscreen` | bool | `false` | Hold rotation while any window is fullscreen. A due switch happens when it leaves fullscreen. |
| `recursive` | bool | `false` | Include subfolders when picking. |

## `[[wallpaper.favorite]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `builtin_palette` | string |  | Palette name when `palette_source = "builtin"`. |
| `palette_source` | enum |  | Use a particular palette source while this favorite is active. |
| `path` | string |  | Image path or `color:#RRGGBB`. |
| `theme_mode` | enum |  | Use `auto`, `light` or `dark` while this favorite is active. |
| `wallpaper_scheme` | string |  | Scheme when `palette_source = "wallpaper"`, for example `m3-content`. |

## `[backdrop]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `blur_intensity` | float | `0.5` | `0.0` no blur to `1.0` maximum blur. |
| `enabled` | bool | `false` | Render the backdrop surface. |
| `tint_intensity` | float | `0.3` | `0.0` no tint to `1.0` fully opaque tint. |

## `[theme]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `builtin` | string | `"Noctalia"` | Name of a bundled palette. |
| `community_palette` | string | `"Oxocarbon"` | Name of a downloaded community palette. |
| `custom_palette` | string | `""` | Name of a local palette file without its extension. |
| `mode` | enum | `"dark"` | Use `dark`, `light` or `auto` for the time of day. |
| `pure_black_dark` | bool | `false` | Use black backgrounds in dark mode. |
| `shell_mode` | enum | `"follow"` | Use `follow` to match apps, or set a separate mode for panels. |
| `source` | enum | `"builtin"` | Choose `builtin`, `wallpaper`, `community` or `custom`. |
| `sync_color_scheme` | bool | `true` | Tell apps whether you prefer light or dark mode. |
| `terminal_colors` | enum | `"palette"` | Use the palette or standard terminal colors. |
| `wallpaper_scheme` | string | `"m3-content"` | Color generation method for wallpaper palettes. |

## `[theme.templates]`

Built-in templates write a separate theme file. Umbriel and Luciole read `pollen-theme.toml` in their own configuration folders. Your [Umbriel colors](borders.md#colors) and [Luciole colors](luciole-colors.md) take priority over generated colors.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `builtin_ids` | string array | `[]` | Built-in templates to apply. |
| `community_ids` | string array | `[]` | Community templates to fetch and apply. |
| `enable_builtin_templates` | bool | `true` | Allow built-in templates to run. |
| `enable_community_templates` | bool | `true` | Allow community templates to run. |

## `[theme.templates.user.<name>]`

Use a separate name for each template. Check `output_path` before enabling it. A custom template can replace an existing file.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `input_path` | string |  | File containing the template. |
| `output_path` | string or string array |  | Where to write the result. |
| `post_hook` | string |  | Command to run after writing the file. |
