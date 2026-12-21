---
section: Pollen
config: pollen
order: 5
icon: book
label: Bars and dock
---

# Bars, widget placement and dock

Give each bar its own name. For example, `[bar.main]` defines a bar called `main`. See [Arrange the bar](../bar.md) to do this in Settings.

## `[bar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `order` | string array | `["default"]` | Names of bars in display order. |

## `[bar.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `auto_hide` | bool | `false` | Slide the bar out of view when the pointer leaves. |
| `auto_hide_delay_ms` | int | `0` | Wait this many milliseconds before hiding. |
| `auto_hide_reserve_space` | bool | `false` | Keep space for the hidden bar. |
| `background_opacity` | float | `1.0` | `0.0` (transparent) to `1.0` (opaque). |
| `border` | color | `"outline_variant"` | Outline color role or hex color. |
| `border_width` | float | `0.0` | Inside outline width in pixels. `0` disables it. |
| `capsule` | bool | `false` | `true` gives every widget a capsule unless `[widget.*]` sets `capsule = false`. |
| `capsule_border` | color |  | Color role for the capsule border or hex value. |
| `capsule_border_width` | float | `1.0` | Capsule outline thickness in logical pixels before `scale` is applied (clamped 0 to 8). |
| `capsule_fill` | color | `"surface_container"` | Default capsule background color role or hex value. |
| `capsule_foreground` | color |  | Default icon + label color role for capped widgets or hex value. |
| `capsule_opacity` | float | `1.0` | Capsule background opacity (0.0 to 1.0). |
| `capsule_padding` | float | `6.0` | Inner padding in logical pixels before `scale` is applied (clamped 0 to 48). |
| `capsule_radius` | float |  | Default capsule corner radius in logical pixels before `scale` is applied (clamped 0 to 80). |
| `capsule_thickness` | float | `0.76` | Widget capsule size across the bar, as a fraction of bar thickness. |
| `center` | string array | `["clock"]` | Ordered list of widgets in the center area. |
| `color` | color |  | Default icon + label color role for every widget on this bar or hex value. |
| `compositor_blur` | bool | `true` | Blur the background behind the bar, its attached panel and the optional screen frame. |
| `concave_edge_corners` | bool | `true` | Carve the screen-edge corners inward. |
| `enabled` | bool | `true` | Show or hide this bar. |
| `end` | string array | `["media", "tray", "notifications", "clipboard", "network", "bluetooth", "volume", "brightness", "battery", "control-center", "session"]` | Ordered list of widgets in the end area. |
| `font_family` | string |  | Typeface for this bar's widgets. |
| `font_scale` | float | `1.0` | Text-only multiplier, `0.2` to `2.5`. |
| `font_weight` | int | `500` | CSS weight `100` to `1000` (400 regular, 700 bold) for widget labels. |
| `frame_thickness` | int | `0` | On Umbriel, extend the bar background around the screen. Thickness in logical pixels, clamped to 0 through 32. `0` disables the frame. |
| `hover_highlight` | bool | `true` | Softly tint the widget under the mouse pointer with its own foreground color. |
| `icon_color` | color |  | Overrides `color` for icons only on this bar or hex value. |
| `layer` | string | `"top"` | `top`, `overlay` (above fullscreen apps) or `auto`. |
| `margin_edge` | int | `0` | Distance from the nearest screen edge. |
| `margin_ends` | int | `100` | Space at each end, in pixels or as a percentage of the screen length. |
| `margin_opposite_edge` | int | `0` | Extra reserved space on the inward side of the bar. |
| `padding` | int | `14` | Main-axis padding from the bar ends to the start and end sections. |
| `position` | string | `"top"` | `top`, `bottom`, `left` or `right`. |
| `radius` | int | `12` | Corner radius for all corners. |
| `radius_bottom_left` | int | `12` | Radius of the bottom left corner. |
| `radius_bottom_right` | int | `12` | Radius of the bottom right corner. |
| `radius_top_left` | int | `12` | Radius of the top left corner. |
| `radius_top_right` | int | `12` | Radius of the top right corner. |
| `reserve_space` | bool | `true` | Reserve a compositor exclusive zone so windows are pushed away. |
| `scale` | float | `1.0` | Content scale for icons, spacing and base text size. |
| `shadow` | bool | `true` | Cast the global shadow. |
| `show_on_workspace_switch` | bool | `true` | Briefly show the bar when switching workspaces. |
| `show_tooltip` | bool | `true` | Show hover tooltips for widgets on this bar. |
| `smart_auto_hide` | bool | `false` | Keep the bar visible on empty workspaces. |
| `start` | string array | `["launcher", "wallpaper", "workspaces"]` | Ordered list of widgets in the start area. |
| `thickness` | int | `34` | Bar size across its axis (height for horizontal, width for vertical). |
| `widget_spacing` | int | `6` | Gap between widgets within a section. |

## `[bar.<name>.monitor.<name>]`

For example, `[bar.main.monitor.desk]` changes the main bar for one display. Use the same keys as the bar to override individual options.

Set `frame_thickness = 0` here to turn off the frame on just this display. The frame reserves space only where the bar hasn't already done so. With a 34 px reserved top bar and an 8 px frame, normal windows start 34 px from the top and 8 px from the other edges.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `match` | string |  | Display to override. |

## `[[bar.<name>.capsule_group]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accordion` | bool | `false` | Keep only the first widget visible until the pointer moves over the group. |
| `accordion_delay_ms` | int |  | How long to hover before the group expands, in milliseconds. |
| `accordion_direction` | enum | `"end"` | Side where extra widgets appear when the group expands. |
| `accordion_duration` | int |  | Duration of the unfold and collapse animations in milliseconds (0 to 2000, 0 is instant). |
| `border` | color |  | Color role for the capsule border or hex value. |
| `border_width` | float | `1.0` | Capsule outline thickness in logical pixels (clamped 0 to 8). |
| `enabled` | bool | `true` | Show or hide the entire group on the bar. |
| `fill` | color | `"surface_container"` | Background color role for the shared capsule or hex value. |
| `foreground` | color |  | Icon + label color role for all widgets inside this group or hex value. |
| `id` | string |  | Group identifier. |
| `members` | string array | `[]` | Ordered list of widget names belonging to this group. |
| `opacity` | float | `1.0` | Capsule background opacity (0.0 to 1.0). |
| `padding` | float | `6.0` | Inner padding between the capsule edge and its widgets, in logical pixels (clamped 0 to 48). |
| `radius` | float |  | Capsule corner radius in logical pixels (0 to 80). |
| `widget_spacing` | int |  | Gap between the group's widgets, in logical pixels. |

## `[dock]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active_monitor_only` | bool | `false` | Only show apps and windows from the active monitor. |
| `active_opacity` | float | `1.0` | Opacity for the focused app. |
| `active_scale` | float | `1.0` | Icon scale for the focused app, 0.1 to 1.75. |
| `auto_hide` | bool | `false` | Pointer auto-hide. |
| `auto_hide_reveal_delay_ms` | int | `250` | Pointer dwell on the edge before revealing, 0 to 2000 ms. |
| `background_opacity` | float | `0.88` | Background opacity. |
| `border` | color | `"outline_variant"` | Outline color role or hex color. |
| `border_width` | float | `0.0` | Inside outline width in pixels. `0` disables it. |
| `colorize_icons` | bool | `false` | Tint app icons. |
| `compositor_blur` | bool | `true` | Blur the background behind a translucent dock. |
| `concave_edge_corners` | bool | `true` | Invert the two corners on the screen-edge side so the dock flares into the edge. |
| `cross_axis_padding` | int | `8` | Inner padding across the icon row. |
| `enabled` | bool | `false` | Show the dock. |
| `icon_saturation` | float | `1.0` | `0` (grayscale) to `1` (original colors). |
| `icon_shadow` | bool | `false` | Soft shadow following each app image's shape (not glyph fallbacks). |
| `icon_size` | int | `48` | Icon size in pixels. |
| `inactive_opacity` | float | `0.85` | Opacity for other apps. |
| `inactive_scale` | float | `0.85` | Icon scale for other apps, 0.1 to 1.0. |
| `item_spacing` | int | `6` | Gap between items in pixels. |
| `launcher_custom_image` | string | `""` | Path to an image that replaces the launcher icon. |
| `launcher_custom_image_colorize` | bool | `false` | Tint the custom image with the icon color. |
| `launcher_icon` | string | `"grid-dots"` | Tabler glyph for the button. |
| `launcher_position` | enum | `"none"` | `none`, `start` or `end`. |
| `layer` | string | `"top"` | `top` or `overlay`. |
| `magnification` | bool | `true` | Magnify icons near the pointer. |
| `magnification_scale` | float | `1.45` | Maximum scale at the pointer, 1.0 to 2.0. |
| `main_axis_padding` | int | `16` | Inner padding along the icon row. |
| `margin_edge` | int | `0` | Distance from the screen edge. |
| `margin_ends` | int | `0` | Space at each end, in pixels or as a percentage of the screen length. |
| `pinned` | string array | `[]` | App IDs to keep in the dock, in display order. |
| `position` | enum | `"bottom"` | `top`, `bottom`, `left` or `right`. |
| `radius` | int | `16` | Radius for all four corners. |
| `radius_bottom_left` | int | `16` | Radius of the bottom left corner. |
| `radius_bottom_right` | int | `16` | Radius of the bottom right corner. |
| `radius_top_left` | int | `16` | Radius of the top left corner. |
| `radius_top_right` | int | `16` | Radius of the top right corner. |
| `reserve_space` | bool | `true` | Reserve a compositor exclusive zone so windows are pushed away. |
| `shadow` | bool | `true` | Cast the global shadow from `[shell.shadow]`. |
| `show_dots` | bool | `false` | Running-window dots below icons. |
| `show_instance_count` | bool | `true` | Badge with the window count when an app has 2+ windows. |
| `show_running` | bool | `true` | Also show running apps that aren't pinned. |
| `smart_auto_hide` | bool | `false` | Hide while the active workspace has windows. |

## `[dock.monitor.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `match` | string |  | Display to override. |

## `[widget.<name>]`

Use a widget’s name in a bar’s `start`, `center` or `end` list. For individual controls see [bar widget keys](bar-widgets.md).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `anchor` | bool | `false` | Pin this widget as the center lane's alignment anchor. |
| `capsule` | bool |  | Draw a background around this widget. Omit to inherit the bar setting. |
| `capsule_border` | color |  | Color role for the capsule border or hex value. |
| `capsule_border_width` | float |  | Per-widget capsule outline thickness (0 to 8). |
| `capsule_fill` | color |  | Capsule background color role or hex value. |
| `capsule_foreground` | color |  | Icon + label color role when capsule is visible or hex value. |
| `capsule_opacity` | float |  | Per-widget capsule background opacity. |
| `capsule_padding` | float |  | Per-widget inner padding (0 to 48). |
| `capsule_radius` | float |  | Per-widget corner radius (0 to 80). |
| `color` | color |  | Icon + label color role with or without capsule or hex value. |
| `custom_label` | string | `""` | Extra text beside the widget. |
| `enabled` | bool | `true` | Show or hide this widget on the bar. |
| `font_family` | string |  | Typeface for this widget. |
| `font_scale` | float | `1.0` | Additional text-only multiplier for this widget, combined with the owning bar's `font_scale` (clamped 0.2 to 2.5). |
| `font_weight` | int |  | CSS font weight `100` to `1000`. |
| `glyph_position` | enum | `"before"` | `"before"` places the glyph before the value (left on top/bottom bars, above on left/right bars). `"after"` swaps them. |
| `icon_color` | color |  | Overrides `color` for icons only. |
| `interactive` | bool | `false` | Let the widget respond to pointer actions and show hover information. |
| `peek` | bool | `false` | Show only the glyph. Reveal the value while the widget is hovered. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `scale` | float | `1.0` | Multiplies the owning bar's `scale` for this widget only (clamped 0.2 to 2.5). |
| `scroll_repeat` | string | `"auto"` | Choose `gesture` for one action per scroll gesture, `steps` for each step or `auto` to follow the action. |
| `show_glyph` | bool | `true` | Show the widget icon. |
| `show_tooltip` | bool |  | Show this widget's hover tooltips. |
| `type` | string | `"active_window"` | Built-in widget type or plugin entry to use. |

## `[widget.<name>.actions]`

Use a desktop command without the `pollen-msg` prefix, or `none` to disable a gesture. Quote arguments containing spaces, for example `left = 'notification-show "Hello there"'`. Only `exec` runs a shell command.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `back` | string |  | Thumb button, back. |
| `forward` | string |  | Thumb button, forward. |
| `left` | string |  | Left click. |
| `middle` | string |  | Middle click. |
| `right` | string |  | Right click. |
| `scroll_down` | string |  | Wheel or touchpad, down. |
| `scroll_left` | string |  | Wheel or touchpad, left. |
| `scroll_right` | string |  | Wheel or touchpad, right. |
| `scroll_up` | string |  | Wheel or touchpad, up. |
