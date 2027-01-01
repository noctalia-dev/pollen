---
section: Umbriel
config: umbriel
order: 2
icon: layout
---

# Window layouts

Choose the layout for new workspaces here. For exceptions, set the layout for a [display](outputs.md) or an [individual workspace](workspaces.md). [Compare layouts](../../layouts.md) to see how each arranges windows.

A Pollen session starts with `mode = "stacking"`. If you have your own `umbriel/config.toml`, it replaces the session defaults and the values below apply.

## `[layout]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `client_maximize` | enum | `"column"` | Choose `column` for normal layout maximization or `edges` to fill the usable area without gaps, margins or borders. |
| `extent_presets` | float array | `[0.3333333, 0.5, 0.6666667]` | Sizes available when cycling through presets. Choose fractions from `0.1` to `4.0`. Only scrolling columns support values over `1.0`. |
| `gap` | int | `8` | Gap between windows in logical pixels. |
| `mode` | enum | `"scrolling"` | Default layout. Choose `stacking`, `scrolling`, `dwindle` or `master`. |
| `new_exits_fullscreen` | enum or array | `[]` | Kinds of arriving window that make a fullscreen window on the workspace leave fullscreen: any of `tiled`, `floating` and `pinned`, or `all`. |
| `new_floating_placement` | enum | `"center"` | Where a new floating window opens: `center`, at the `cursor`, at a `random` position or in the `remaining` free space. |

## `[layout.struts]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bottom` | int | `0` | Reserve space along the bottom edge of the screen. |
| `left` | int | `0` | Reserve space along the left edge of the screen. |
| `right` | int | `0` | Reserve space along the right edge of the screen. |
| `top` | int | `0` | Reserve space along the top edge of the screen. |

## `[layout.stacking]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `drop_zones` | bool | `true` | Preview and place windows when you drag them to a screen edge or corner. |

## `[layout.stacking.drop_zone_actions]`

Choose what happens at each edge (`top`, `bottom`, `left`, `right`) and corner (`top_left`, `top_right`, `bottom_left`, `bottom_right`). For example, use `top = "maximize"` to fill the screen when dropping a window at the top.

| Value | What it does |
| --- | --- |
| `region` | Fill the matching half or quarter. This is the default. |
| `maximize` | Maximize within the layout’s gaps. |
| `edges` | Maximize without gaps, struts or borders. |
| `none` | Turn this zone off. |

## `[layout.scrolling]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `center_focused` | enum | `"never"` | Use `"never"`, `"always"`, or `"on_overflow"` to control focus centering. |
| `center_on_overview_select` | bool | `false` | Center the column picked in the overview on close, like `column-center`, whatever `center_focused` says. |
| `center_underfull_strip` | bool | `true` | Center a strip narrower than the viewport. |
| `default_extent_fraction` | float |  | Initial column extent from 0.1 to 4.0 (above 1.0 spans several viewports). The packaged config uses `0.5`. |
| `scroll_step` | int | `60` | Logical pixels the strip moves per `layout-scroll-*` action, 1 to 1000. Global only. Scrolling inside applications is unaffected. |
| `title_bar_pan` | bool | `false` | Scroll the strip by dragging a title bar along it, instead of moving the window. Global only. |
| `underfull_strip_align` | enum |  | Rest a strip narrower than the screen against the `left`, `right`, `top` or `bottom`, or in the `center`. Takes priority over `center_underfull_strip`. A side that does not lie along the strip centers it. |

## `[layout.dwindle]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `new_toward_cursor` | bool | `false` | Place a new window on the half of the focused tile nearer the pointer. |
| `preserve_split` | bool | `false` | Keep each split direction fixed after creation. |

## `[layout.master]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `default_width_fraction` | float | `0.55` | Initial master-area fraction. |
| `new_becomes_master` | bool | `false` | Give the master slot to each new window. |
| `new_on_top` | bool | `true` | Put new stack windows at the top. |
| `position` | enum | `"left"` | Use `"left"`, `"right"`, or `"center"`. |

## `[layout.tabs]`

For the look of the tabs, see [tab bar appearance](decorations.md#appearance-tabbar).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `default_display` | enum | `"normal"` | Use `normal` for separate windows or `tabbed` for tab groups in new columns and master areas. |
| `middle_click_closes` | bool | `false` | Close a tab with a middle click on its slot. |
| `new_tab_position` | enum | `"end"` | Insert a window at the `end` of the group or `after_active` to put it beside the current tab. |
| `scroll_switches_tabs` | bool | `true` | Step through tabs with the wheel over the bar. |
| `wrap_focus` | bool | `true` | Wrap `column-focus-tab-next` and `column-focus-tab-previous` at the ends. |
