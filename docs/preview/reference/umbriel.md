---
section: Umbriel reference
config: umbriel
order: 2
icon: layout
label: Window layouts
---

# Window layouts

Choose the layout for new workspaces here. For exceptions, set the layout for a [display](outputs.md) or an [individual workspace](workspaces.md). [Compare layouts](../layouts.md) to see how each arranges windows.

## `[layout]`

| Key | What it controls |
| --- | --- |
| `client_maximize` | Choose `column` for normal layout maximization or `edges` to fill the usable area without gaps, margins or borders. |
| `extent_presets` | Sizes available when cycling through presets. Choose fractions from `0.1` to `4.0`. Only scrolling columns support values over `1.0`. |
| `gap` | Gap between windows in logical pixels. |
| `mode` | Default layout. Choose `stacking`, `scrolling`, `dwindle` or `master`. |
| `new_exits_fullscreen` | Kinds of arriving window that make a fullscreen window on the workspace leave fullscreen. |

## `[layout.struts]`

| Key | What it controls |
| --- | --- |
| `bottom` | Reserve space along the bottom edge of the screen. |
| `left` | Reserve space along the left edge of the screen. |
| `right` | Reserve space along the right edge of the screen. |
| `top` | Reserve space along the top edge of the screen. |

## `[layout.stacking]`

| Key | What it controls |
| --- | --- |
| `drop_zones` | Preview and place windows when you drag them to a screen edge or corner. |

## `[layout.stacking.drop_zone_actions]`

Choose what happens at each edge (`top`, `bottom`, `left`, `right`) and corner (`top_left`, `top_right`, `bottom_left`, `bottom_right`). For example, use `top = "maximize"` to fill the screen when dropping a window at the top.

## `[layout.scrolling]`

| Key | What it controls |
| --- | --- |
| `center_focused` | Use `"never"`, `"always"`, or `"on_overflow"` to control focus centering. |
| `center_on_overview_select` | Center the column picked in the overview on close, like `column-center`, whatever `center_focused` says. |
| `center_underfull_strip` | Center a strip narrower than the viewport. |
| `default_extent_fraction` | Initial column extent from 0.1 to 4.0 (above 1.0 spans several viewports). The packaged config uses `0.5`. |
| `scroll_step` | Logical pixels the strip moves per `layout-scroll-*` action, 1 to 1000. Global only. Scrolling inside applications is unaffected. |

## `[layout.dwindle]`

| Key | What it controls |
| --- | --- |
| `new_toward_cursor` | Place a new window on the half of the focused tile nearer the pointer. |
| `preserve_split` | Keep each split direction fixed after creation. |

## `[layout.master]`

| Key | What it controls |
| --- | --- |
| `default_width_fraction` | Initial master-area fraction. |
| `new_becomes_master` | Give the master slot to each new window. |
| `new_on_top` | Put new stack windows at the top. |
| `position` | Use `"left"`, `"right"`, or `"center"`. |

## `[layout.tabs]`

For the look of the tabs, see [tab bar appearance](decorations.md#appearance-tabbar).

| Key | What it controls |
| --- | --- |
| `default_display` | Use `normal` for separate windows or `tabbed` for tab groups in new columns and master areas. |
| `middle_click_closes` | Close a tab with a middle click on its slot. |
| `new_tab_position` | Insert a window at the `end` of the group or `after_active` to put it beside the current tab. |
| `scroll_switches_tabs` | Step through tabs with the wheel over the bar. |
| `wrap_focus` | Wrap `column-focus-tab-next` and `column-focus-tab-previous` at the ends. |
