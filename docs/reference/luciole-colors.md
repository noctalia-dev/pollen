---
section: Luciole
config: luciole-colors
order: 3
icon: palette
label: File manager colors
---

# File manager colors

Luciole reads your palette from `colors.toml`. Your colors take priority over the generated `pollen-theme.toml` in the same folder.

## Choose a palette

Use **Settings → Appearance → Theme** in Luciole to choose a color scheme. To set the choice by hand, change `color_scheme` in [Luciole’s preferences](luciole.md#browser).

| Color scheme | Table in `colors.toml` |
| --- | --- |
| Automatic | `[colors]` |
| Dark | `[dark]` |
| Light | `[light]` |

## `[colors]`

Each table uses the same color names. Pair a background with its text color so you can read the labels on top of it.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `error` | color |  | Error messages and warnings. |
| `error_container` | color |  | Background for controls in the `error` color family. |
| `hover` | color |  | Background under the pointer. |
| `on_error` | color |  | Text and icons on `error`. |
| `on_error_container` | color |  | Text and icons on `error_container`. |
| `on_hover` | color |  | Text and icons on `hover`. |
| `on_primary` | color |  | Text and icons on `primary`. |
| `on_primary_container` | color |  | Text and icons on `primary_container`. |
| `on_secondary` | color |  | Text and icons on `secondary`. |
| `on_secondary_container` | color |  | Text and icons on `secondary_container`. |
| `on_surface` | color |  | Text and icons on `surface`. |
| `on_surface_variant` | color |  | Text and icons on `surface_variant`. |
| `on_tertiary` | color |  | Text and icons on `tertiary`. |
| `on_tertiary_container` | color |  | Text and icons on `tertiary_container`. |
| `outline_variant` | color |  | Borders and separators. |
| `primary` | color |  | Primary accent. |
| `primary_container` | color |  | Background for controls in the `primary` color family. |
| `scrim` | color |  | Tint over the background of an overlay. |
| `secondary` | color |  | Secondary accent. |
| `secondary_container` | color |  | Background for controls in the `secondary` color family. |
| `shadow` | color |  | Shadows cast by controls. |
| `surface` | color |  | Background for the surface layer. |
| `surface_container` | color |  | Background for controls in the `surface` color family. |
| `surface_container_high` | color |  | Background for the surface container high layer. |
| `surface_container_highest` | color |  | Background for the surface container highest layer. |
| `surface_container_low` | color |  | Background for the surface container low layer. |
| `tertiary` | color |  | Tertiary accent. |
| `tertiary_container` | color |  | Background for controls in the `tertiary` color family. |

Use the same names under `[light]` and `[dark]` for the other color schemes. [Change the scheme in Luciole](../file-settings.md).
