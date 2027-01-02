---
section: Pollen Desktop
config: pollen
order: 5
icon: book
---

# Bars

Give each bar its own name. Defining any bars in your files replaces the built-in layout. To keep both bars and change only the [dock](bar-widgets.md#widget-dock), set `[widget.dock]` without defining a bar.

## Default layout

The built-in layout is equivalent to this example. The 34 px top bar keeps the clock and status widgets. The bottom bar stays visible and grows as you open apps.

```toml
[bar]
order = ["default", "bottom"]

[bar.default]
margin_ends = "5%"
widget_spacing = 10
start = ["workspaces", "active_window"]
end = ["tray", "privacy", "notifications", "network", "volume", "battery", "control-center"]

[bar.bottom]
position = "bottom"
thickness = 56
scale = 1.75
fit_content = true
margin_ends = 12
reserve_space = true
auto_hide = "off"
start = []
center = ["launcher", "dock"]
end = []
```

For a single slim bar with the dock next to the workspace switcher, use this instead:

```toml
[bar.main]
start = ["launcher", "wallpaper", "workspaces", "dock"]
```

Use `pollen-msg bar-hide bottom`, `pollen-msg bar-show bottom` or `pollen-msg bar-toggle bottom` to change visibility for this session. For a lasting change, [edit the bar in Settings](../../bar.md) or set `enabled` on a bar in your file.

## `[bar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `order` | string array | `["default", "bottom"]` | Within a layer, earlier bars reserve space first. On a shared edge they sit closer to the edge. At a shared corner the later bar fits in the remaining space. |

## `[bar.<name>]`

These defaults apply to each bar you define, even one named `bottom`. With `fit_content = true`, the bar packs its sections together in order and centers them. Attached panels join it at their usual size. An empty fitted bar reserves no space.

Move the pointer anywhere along the screen edge to reveal a hidden bar, even a short dock. Smart auto-hide leaves the bar visible on empty workspaces.

With `reserve_space` on, even a short bar reserves the **whole screen edge**. For auto-hide, set `auto_hide_reserve_space = true` to release that space while hidden.

All bars use the [shared appearance](shell.md#shell-material), even when floating. Bars that overlap or share an edge with another bar or the [screen frame](shell.md#shell.screen_frame.thickness) have one outline and shadow. A gap of even 1 px or contact at a single point keeps them separate.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `auto_hide` | enum | `"off"` | Choose `on` to hide the bar when the pointer leaves, `smart` to also keep it visible on empty workspaces, or `off`. |
| `auto_hide_delay_ms` | int | `0` | Wait this many milliseconds before hiding after the pointer leaves, at least 120. Also applies to `smart`. |
| `auto_hide_reserve_space` | bool | `false` | Apply `reserve_space` only while the auto-hiding bar is visible. |
| `center` | string array | `["clock"]` | Ordered list of widgets in the center area. |
| `color` | color |  | Default icon + label color role for every widget on this bar or hex value. |
| `concave_edge_corners` | bool | `true` | Curve joins inward where the bar meets the screen edge, frame or another bar, including with `fit_content`. Set to `false` or use a zero radius for square joins. |
| `enabled` | bool | `true` | Show or hide this bar. |
| `end` | string array | `["media", "tray", "notifications", "clipboard", "network", "bluetooth", "volume", "brightness", "battery", "control-center", "session"]` | Ordered list of widgets in the end area. |
| `fit_content` | bool | `false` | Size the bar to its widgets, keeping `margin_ends` as a minimum at each end. |
| `hover_highlight` | bool | `true` | Highlight the widget under the pointer. Turning this off leaves click targets and accordion behavior unchanged. |
| `icon_color` | color |  | Overrides `color` for icons only on this bar or hex value. |
| `layer` | string | `"top"` | `top`, `overlay` (above fullscreen apps) or `auto` (above them only while an attached panel is open). |
| `margin_edge` | int | `0` | Distance from the nearest screen edge. |
| `margin_ends` | int or string | `100` | Space at each end in logical pixels or a percentage such as `"10%"`. Each end is limited to 49% of the display width, or height for vertical bars. |
| `margin_opposite_edge` | int | `0` | Extra reserved space on the inward side of the bar. |
| `padding` | int | `14` | Main-axis padding from the bar ends to the start and end sections, 0 to 80. |
| `position` | string | `"top"` | `top`, `bottom`, `left` or `right`. |
| `radius` | int |  | Fixed corner radius in logical pixels, 0 to 80. Leave unset to scale 12 px with interface rounding. A monitor’s own radius replaces the shared corner settings. |
| `radius_bottom_left` | int |  | Override the bar radius at the bottom left, 0 to 80. |
| `radius_bottom_right` | int |  | Override the bar radius at the bottom right, 0 to 80. |
| `radius_top_left` | int |  | Override the bar radius at the top left, 0 to 80. |
| `radius_top_right` | int |  | Override the bar radius at the top right, 0 to 80. |
| `reserve_space` | bool | `true` | Reserve a compositor exclusive zone so windows are pushed away. |
| `scale` | float | `1.0` | Content scale for icons, spacing and base text size. |
| `show_on_workspace_switch` | bool | `true` | Briefly show the bar when switching workspaces. |
| `show_tooltip` | bool | `true` | Show hover tooltips for widgets on this bar. |
| `start` | string array | `["launcher", "wallpaper", "workspaces"]` | Ordered list of widgets in the start area. |
| `thickness` | int | `34` | Bar size across its axis (height for horizontal, width for vertical), 10 to 120, not counting the [outline](shell.md#shell-material). |
| `widget_spacing` | int | `6` | Gap between widgets within a section, 0 to 32. |

## `[bar.<name>.widget_background]`

These settings style widget and group backgrounds, not the bar itself. The style still applies when `enabled = false` if a widget or group shows a background.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Draw a background behind each widget. |
| `color` | color | `"surface_container"` | Background color role or hex value. |
| `opacity` | float | `1.0` | Background opacity from 0 to 1. |
| `foreground` | color |  | Icon and text color on the background. |
| `border_color` | color |  | Outline color. |
| `border_width` | float | `1.0` | Outline thickness in logical pixels, 0 to 8. |
| `padding` | float | `6.0` | Inner spacing in logical pixels, 0 to 48. |
| `radius` | float |  | Base radius in logical pixels, 0 to 80. Interface rounding scales this value and the automatic radius. |
| `thickness` | float | `0.76` | Background size across the bar as a fraction of bar thickness. |

## `[bar.<name>.empty_space]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `click_through` | bool | `false` | Let clicks in empty bar space reach the window below. Its actions then stop working. |

## `[bar.<name>.empty_space.actions]`

Choose what clicking or scrolling does where no widget covers the bar, or use **Settings → Bars & Panels → Bars → Empty bar space**. By default, a right click opens Control Center.

Use the same keys and commands as [widget actions](#widget-name-actions). Use `none` to turn off a default. On a display with its own table, the gestures you list there override the bar’s, and the rest still apply.

```toml
[bar.main.empty_space.actions]
left = "panel-toggle launcher"
scroll_up = "volume-up"
scroll_down = "volume-down"
```

## `[bar.<name>.font]`

Applies to the text of every widget on this bar.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `family` | string | `""` | Typeface. Leave empty to use the font from `[shell.font]`. |
| `italic` | bool | `false` | Slant the text. |
| `scale` | float | `1.0` | Text-only multiplier, `0.2` to `2.5`. |
| `weight` | int | `500` | CSS weight `100` to `1000` (400 regular, 700 bold). |

## `[bar.<name>.monitor.<name>]`

Use the same keys as the bar to override individual options. For example, to give the slim `main` bar above a different dock on one display, add:

```toml
[bar.main.monitor.desk]
match = "DP-1"
fit_content = true
start = ["launcher", "wallpaper", "workspaces", "dock_2"]

[widget.dock_2]
type = "dock"
group_by_workspace = true
```

Reusing `dock` would share its settings and pins. The name `dock_2` keeps them separate.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `match` | string |  | Display to override. |

## `[bar.<name>.monitor.<name>.widget.<name>]`

Override individual settings of a widget on one display without changing its type. Omitted settings follow the shared widget, including when you change it later. Use the same [widget keys](bar-widgets.md) and nested `font` and `actions` tables as for the shared widget.

```toml
[bar.default.monitor.external]
match = "HDMI-A-1"

[bar.default.monitor.external.widget.workspaces]
enabled = false

[bar.default.monitor.external.widget.clock]
format = "%H:%M:%S"
background = false
```

## `[[bar.<name>.group]]`

Put `group:` followed by the group ID in a bar section. List the widgets inside the group instead of adding them separately to the section.

```toml
[bar.main]
end = ["group:system", "clock"]

[[bar.main.group]]
id = "system"
members = ["network", "volume", "battery"]

[bar.main.group.background]
enabled = false
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accordion` | bool | `false` | Keep only the first widget visible until the pointer moves over the group. |
| `accordion_delay_ms` | int |  | How long to hover before the group expands, in milliseconds. |
| `accordion_direction` | enum | `"end"` | Side where extra widgets appear when the group expands. |
| `accordion_duration` | int |  | Duration of the unfold and collapse animations in milliseconds (0 to 2000, 0 is instant). |
| `enabled` | bool | `true` | Show or hide the entire group on the bar. |
| `id` | string |  | Group identifier. |
| `members` | string array | `[]` | Ordered list of widget names belonging to this group. |
| `widget_spacing` | int |  | Gap between members in logical pixels. Omit to follow the bar’s widget spacing. |

## `[bar.<name>.group.background]`

A group draws one shared background by default, even if the bar’s `widget_background.enabled` is `false`. Set `enabled = false` here to remove the background without hiding the group or disabling its accordion.

Each style setting follows `[bar.<name>.widget_background]` unless overridden here. Only the bar sets `thickness`. Set `border_color = ""` to remove an inherited border.

To style just the clock, put `"group:time"` in a bar section instead of `"clock"`:

```toml
[[bar.main.group]]
id = "time"
members = ["clock"]

[bar.main.group.background]
color = "primary"
foreground = "on_primary"
```

## `[widget.<name>]`

Use a widget’s name in a bar’s `start`, `center` or `end` list. For individual controls see [bar widget keys](bar-widgets.md).

The name doubles as the widget type unless you set `type`. For example, to put `ram` in a bar, define it as a system monitor:

```toml
[widget.ram]
type = "sysmon"
stat = "ram_used"
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `anchor` | bool | `false` | Pin this widget as the center lane's alignment anchor. |
| `background` | bool |  | Show the bar’s widget background. Omit to follow the bar’s default. Grouped widgets use the group’s background instead. |
| `color` | color |  | Icon and text color with or without a background. |
| `custom_label` | string | `""` | Extra text beside the widget. |
| `enabled` | bool | `true` | Show or hide this widget on the bar. |
| `glyph_position` | enum | `"before"` | `"before"` places the glyph before the value (left on top/bottom bars, above on left/right bars). `"after"` swaps them. |
| `icon_color` | color |  | Overrides `color` for icons only. |
| `interactive` | bool | `false` | Let the widget respond to pointer actions and show hover information. |
| `peek` | bool | `false` | Show only the glyph. Reveal the value while the widget is hovered. |
| `peek_delay_ms` | int | `100` | Delay in milliseconds before revealing hidden items. |
| `scale` | float | `1.0` | Multiplies the owning bar's `scale` for this widget only (clamped 0.2 to 2.5). |
| `scroll_repeat` | string | `"auto"` | Choose `gesture` for one action per scroll gesture, `steps` for each step or `auto` to follow the action. |
| `show_glyph` | bool | `true` | Show the widget icon. |
| `show_tooltip` | bool |  | Show this widget's hover tooltips. |
| `type` | string | Widget name | Built-in widget type or plugin entry to use. |

## `[widget.<name>.font]`

Omit a key to use the bar's value.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `family` | string |  | Typeface for this widget. |
| `italic` | bool |  | Slant this widget's text. |
| `scale` | float | `1.0` | Text-only multiplier, combined with the bar's `scale` in `font` (clamped 0.2 to 2.5). |
| `weight` | int |  | CSS weight `100` to `1000`. |

## `[widget.<name>.actions]`

Use a [desktop command](commands.md) without the `pollen-msg` prefix, or `none` to disable a gesture. Quote arguments containing spaces, for example `left = 'notification-show "Hello there"'`. Only `exec` runs a shell command.

A widget binding takes precedence over the bar’s binding, then the widget type’s defaults. Remove the binding to follow those defaults again. Middle-click normally opens the clicked widget’s settings. Clicks reserved for individual items, such as Dock icons, cannot be reassigned.

```toml
[widget.clock.actions]
left = "panel-toggle control-center calendar"
right = "none"
middle = "settings-open-widget"
```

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
