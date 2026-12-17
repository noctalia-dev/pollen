---
section: Pollen reference
config: pollen
order: 4
icon: book
label: Wallpaper and colors
---

# Wallpaper, colors and templates

Start with the [wallpaper picker](../wallpaper.md) or [choose a palette](../colors.md). A favorite picture can override your usual palette while it is active.

## `[wallpaper]`

| Key | What it controls |
| --- | --- |
| `directory` | Folder browsed by the picker, launcher provider, and rotation. |
| `directory_dark` | Folder used when the theme mode is Dark. |
| `directory_light` | Folder used when the theme mode is Light. |
| `edge_smoothness` | Softness of effect edges, `0.0` to `1.0`. |
| `enabled` | Draw wallpapers. |
| `fill_color` | Color behind image wallpapers and in uncovered areas for `center` and `fit`. |
| `fill_mode` | How to frame a picture. Choose `center`, `crop`, `fit`, `stretch`, `repeat` or `span`. |
| `per_monitor_directories` | Enable `[wallpaper.monitor.<name>]` directory overrides. |
| `sync_transitions` | All monitors use the same effect and parameters per change. |
| `transition` | Set of effects to choose from when changing the background. |
| `transition_duration` | Transition length in milliseconds. |
| `transition_on_startup` | Fade in the first wallpaper from black at startup. |

## `[wallpaper.default]`

| Key | What it controls |
| --- | --- |
| `path` | Initial image for every display. |

## `[wallpaper.automation]`

| Key | What it controls |
| --- | --- |
| `enabled` | Pick a wallpaper at startup, then every interval, applied to all outputs in sync. |
| `interval_seconds` | Seconds between changes. |
| `order` | Pick images at random or cycle through them alphabetically. |
| `pause_on_fullscreen` | Hold rotation while any window is fullscreen. A due switch happens when it leaves fullscreen. |
| `recursive` | Include subfolders when picking. |

## `[[wallpaper.favorite]]`

| Key | What it controls |
| --- | --- |
| `builtin_palette` | Palette name when `palette_source = "builtin"`. |
| `palette_source` | Use a particular palette source while this favorite is active. |
| `path` | Image path or `color:#RRGGBB`. |
| `theme_mode` | Use `auto`, `light` or `dark` while this favorite is active. |
| `wallpaper_scheme` | Scheme when `palette_source = "wallpaper"`, for example `m3-content`. |

## `[backdrop]`

| Key | What it controls |
| --- | --- |
| `blur_intensity` | `0.0` no blur to `1.0` maximum blur. |
| `enabled` | Render the backdrop surface. |
| `tint_intensity` | `0.0` no tint to `1.0` fully opaque tint. |

## `[theme]`

| Key | What it controls |
| --- | --- |
| `builtin` | Name of a bundled palette. |
| `community_palette` | Name of a downloaded community palette. |
| `custom_palette` | Name of a local palette file without its extension. |
| `mode` | Use `dark`, `light` or `auto` for the time of day. |
| `pure_black_dark` | Use black backgrounds in dark mode. |
| `shell_mode` | Use `follow` to match apps, or set a separate mode for panels. |
| `source` | Choose `builtin`, `wallpaper`, `community` or `custom`. |
| `sync_color_scheme` | Tell apps whether you prefer light or dark mode. |
| `terminal_colors` | Use the palette or standard terminal colors. |
| `wallpaper_scheme` | Color generation method for wallpaper palettes. |

## `[theme.templates]`

Built-in templates write a separate theme file. Umbriel and Luciole read `pollen-theme.toml` in their own configuration folders. Your [Umbriel colors](borders.md#colors) and [Luciole colors](luciole-colors.md) take priority over generated colors.

| Key | What it controls |
| --- | --- |
| `builtin_ids` | Built-in templates to apply. |
| `community_ids` | Community templates to fetch and apply. |
| `enable_builtin_templates` | Allow built-in templates to run. |
| `enable_community_templates` | Allow community templates to run. |

## `[theme.templates.user.<name>]`

Use a separate name for each template. Check `output_path` before enabling it. A custom template can replace an existing file.

| Key | What it controls |
| --- | --- |
| `input_path` | File containing the template. |
| `output_path` | Where to write the result. |
| `post_hook` | Command to run after writing the file. |
