---
section: Reference
order: 5
icon: book
label: Bars and dock
---

# Bars, widget placement and dock

Give each bar its own name. For example, `[bar.main]` defines a bar called `main`. See [Arrange the bar](../bar.md) to do this in Settings.

## `[bar]`

| Key | What it controls |
| --- | --- |
| `order` | Names of bars in display order. |

## `[bar.<name>]`

| Key | What it controls |
| --- | --- |
| `auto_hide` | Slide the bar out of view when the pointer leaves. |
| `auto_hide_delay_ms` | Wait this many milliseconds before hiding. |
| `auto_hide_reserve_space` | Keep space for the hidden bar. |
| `background_opacity` | `0.0` (transparent) to `1.0` (opaque). |
| `border` | Outline color role or hex color. |
| `border_width` | Inside outline width in pixels. `0` disables it. |
| `capsule` | `true` gives every widget a capsule unless `[widget.*]` sets `capsule = false`. |
| `capsule_border` | Color role for the capsule border or hex value. |
| `capsule_border_width` | Capsule outline thickness in logical pixels before `scale` is applied (clamped 0 to 8). |
| `capsule_fill` | Default capsule background color role or hex value. |
| `capsule_foreground` | Default icon + label color role for capped widgets or hex value. |
| `capsule_opacity` | Capsule background opacity (0.0 to 1.0). |
| `capsule_padding` | Inner padding in logical pixels before `scale` is applied (clamped 0 to 48). |
| `capsule_radius` | Default capsule corner radius in logical pixels before `scale` is applied (clamped 0 to 80). |
| `capsule_thickness` | Widget capsule size across the bar, as a fraction of bar thickness. |
| `center` | Ordered list of widgets in the center area. |
| `color` | Default icon + label color role for every widget on this bar or hex value. |
| `compositor_blur` | Publish the bar shape as a blur region on compositors with `ext-background-effect-v1`. |
| `concave_edge_corners` | Carve the screen-edge corners inward. |
| `contact_shadow` | Dark gradient at the seam between an attached panel and the bar. |
| `enabled` | Show or hide this bar. |
| `end` | Ordered list of widgets in the end area. |
| `font_family` | Typeface for this bar's widgets. |
| `font_scale` | Text-only multiplier, `0.2` to `2.5`. |
| `font_weight` | CSS weight `100` to `1000` (400 regular, 700 bold) for widget labels. |
| `hover_highlight` | Softly tint the widget under the mouse pointer with its own foreground color. |
| `icon_color` | Overrides `color` for icons only on this bar or hex value. |
| `layer` | `top`, `overlay` (above fullscreen apps) or `auto`. |
| `margin_edge` | Distance from the nearest screen edge. |
| `margin_ends` | Space at each end, in pixels or as a percentage of the screen length. |
| `margin_opposite_edge` | Extra reserved space on the inward side of the bar. |
| `padding` | Main-axis padding from the bar ends to the start and end sections. |
| `panel_overlap` | Logical pixels an attached panel overlaps the bar to hide the seam. |
| `position` | `top`, `bottom`, `left` or `right`. |
| `radius` | Corner radius for all corners. |
| `radius_bottom_left` | Radius of the bottom left corner. |
| `radius_bottom_right` | Radius of the bottom right corner. |
| `radius_top_left` | Radius of the top left corner. |
| `radius_top_right` | Radius of the top right corner. |
| `reserve_space` | Reserve a compositor exclusive zone so windows are pushed away. |
| `scale` | Content scale for icons, spacing and base text size. |
| `shadow` | Cast the global shadow. |
| `show_on_workspace_switch` | Briefly show the bar when switching workspaces. |
| `show_tooltip` | Show hover tooltips for widgets on this bar. |
| `smart_auto_hide` | Keep the bar visible on empty workspaces. |
| `start` | Ordered list of widgets in the start area. |
| `thickness` | Bar size across its axis (height for horizontal, width for vertical). |
| `widget_spacing` | Gap between widgets within a section. |

## `[bar.<name>.monitor.<name>]`

For example, `[bar.main.monitor.desk]` changes the main bar for one display. Use the same keys as the bar to override individual options.

| Key | What it controls |
| --- | --- |
| `match` | Display to override. |

## `[[bar.<name>.capsule_group]]`

| Key | What it controls |
| --- | --- |
| `accordion` | Keep only the first widget visible until the pointer moves over the group. |
| `accordion_delay_ms` | How long to hover before the group expands, in milliseconds. |
| `accordion_direction` | Side where extra widgets appear when the group expands. |
| `accordion_duration` | Duration of the unfold and collapse animations in milliseconds (0 to 2000, 0 is instant). |
| `border` | Color role for the capsule border or hex value. |
| `border_width` | Capsule outline thickness in logical pixels (clamped 0 to 8). |
| `enabled` | Show or hide the entire group on the bar. |
| `fill` | Background color role for the shared capsule or hex value. |
| `foreground` | Icon + label color role for all widgets inside this group or hex value. |
| `id` | Group identifier. |
| `members` | Ordered list of widget names belonging to this group. |
| `opacity` | Capsule background opacity (0.0 to 1.0). |
| `padding` | Inner padding between the capsule edge and its widgets, in logical pixels (clamped 0 to 48). |
| `radius` | Capsule corner radius in logical pixels (0 to 80). |
| `widget_spacing` | Gap between the group's widgets, in logical pixels. |

## `[dock]`

| Key | What it controls |
| --- | --- |
| `active_monitor_only` | Only show apps and windows from the active monitor. |
| `active_opacity` | Opacity for the focused app. |
| `active_scale` | Icon scale for the focused app, 0.1 to 1.75. |
| `auto_hide` | Pointer auto-hide. |
| `auto_hide_reveal_delay_ms` | Pointer dwell on the edge before revealing, 0 to 2000 ms. |
| `background_opacity` | Background opacity. |
| `border` | Outline color role or hex color. |
| `border_width` | Inside outline width in pixels. `0` disables it. |
| `colorize_icons` | Tint app icons. |
| `compositor_blur` | Publish the dock shape as a blur region on compositors with `ext-background-effect-v1`. |
| `concave_edge_corners` | Invert the two corners on the screen-edge side so the dock flares into the edge. |
| `cross_axis_padding` | Inner padding across the icon row. |
| `enabled` | Show the dock. |
| `icon_saturation` | `0` (grayscale) to `1` (original colors). |
| `icon_shadow` | Soft shadow following each app image's shape (not glyph fallbacks). |
| `icon_size` | Icon size in pixels. |
| `inactive_opacity` | Opacity for other apps. |
| `inactive_scale` | Icon scale for other apps, 0.1 to 1.0. |
| `item_spacing` | Gap between items in pixels. |
| `launcher_custom_image` | Path to an image that replaces the launcher icon. |
| `launcher_custom_image_colorize` | Tint the custom image with the icon color. |
| `launcher_icon` | Tabler glyph for the button. |
| `launcher_position` | `none`, `start` or `end`. |
| `layer` | `top` or `overlay`. |
| `magnification` | Magnify icons near the pointer. |
| `magnification_scale` | Maximum scale at the pointer, 1.0 to 2.0. |
| `main_axis_padding` | Inner padding along the icon row. |
| `margin_edge` | Distance from the screen edge. |
| `margin_ends` | Space at each end, in pixels or as a percentage of the screen length. |
| `pinned` | App IDs to keep in the dock, in display order. |
| `position` | `top`, `bottom`, `left` or `right`. |
| `radius` | Radius for all four corners. |
| `radius_bottom_left` | Radius of the bottom left corner. |
| `radius_bottom_right` | Radius of the bottom right corner. |
| `radius_top_left` | Radius of the top left corner. |
| `radius_top_right` | Radius of the top right corner. |
| `reserve_space` | Reserve a compositor exclusive zone so windows are pushed away. |
| `shadow` | Cast the global shadow from `[shell.shadow]`. |
| `show_dots` | Running-window dots below icons. |
| `show_instance_count` | Badge with the window count when an app has 2+ windows. |
| `show_running` | Also show running apps that aren't pinned. |
| `smart_auto_hide` | Hide while the active workspace has windows. |

## `[dock.monitor.<name>]`

| Key | What it controls |
| --- | --- |
| `match` | Display to override. |

## `[widget.<name>]`

Use a widget’s name in a bar’s `start`, `center` or `end` list. For individual controls see [bar widget keys](bar-widgets.md).

| Key | What it controls |
| --- | --- |
| `anchor` | Pin this widget as the center lane's alignment anchor. |
| `capsule` | Draw a background around this widget. Omit to inherit the bar setting. |
| `capsule_border` | Color role for the capsule border or hex value. |
| `capsule_border_width` | Per-widget capsule outline thickness (0 to 8). |
| `capsule_fill` | Capsule background color role or hex value. |
| `capsule_foreground` | Icon + label color role when capsule is visible or hex value. |
| `capsule_opacity` | Per-widget capsule background opacity. |
| `capsule_padding` | Per-widget inner padding (0 to 48). |
| `capsule_radius` | Per-widget corner radius (0 to 80). |
| `color` | Icon + label color role with or without capsule or hex value. |
| `custom_label` | Extra text beside the widget. |
| `enabled` | Show or hide this widget on the bar. |
| `font_family` | Typeface for this widget. |
| `font_scale` | Additional text-only multiplier for this widget, combined with the owning bar's `font_scale` (clamped 0.2 to 2.5). |
| `font_weight` | CSS font weight `100` to `1000`. |
| `glyph_position` | `"before"` places the glyph before the value (left on top/bottom bars, above on left/right bars). `"after"` swaps them. |
| `icon_color` | Overrides `color` for icons only. |
| `interactive` | Let the widget respond to pointer actions and show hover information. |
| `peek` | Show only the glyph. Reveal the value while the widget is hovered. |
| `peek_delay_ms` | Delay in milliseconds before revealing hidden items. |
| `scale` | Multiplies the owning bar's `scale` for this widget only (clamped 0.2 to 2.5). |
| `scroll_repeat` | Choose `gesture` for one action per scroll gesture, `steps` for each step or `auto` to follow the action. |
| `show_glyph` | Show the widget icon. |
| `show_tooltip` | Show this widget's hover tooltips. |
| `type` | Built-in widget type or plugin entry to use. |

## `[widget.<name>.actions]`

Set a gesture to a command, or use `none` to disable it. See [widget actions](https://docs.noctalia.dev/noctalia/bar/actions/) for command arguments.

| Key | What it controls |
| --- | --- |
| `back` | Thumb button, back. |
| `forward` | Thumb button, forward. |
| `left` | Left click. |
| `middle` | Middle click. |
| `right` | Right click. |
| `scroll_down` | Wheel or touchpad, down. |
| `scroll_left` | Wheel or touchpad, left. |
| `scroll_right` | Wheel or touchpad, right. |
| `scroll_up` | Wheel or touchpad, up. |
