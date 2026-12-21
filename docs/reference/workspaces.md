---
section: Umbriel
config: umbriel
order: 3
icon: layers
label: Workspaces and overview
---

# Workspaces and overview

[Move between workspaces](../workspaces.md) using the overview. Choose how many workspaces belong to each screen in the [display settings](outputs.md).

## `[workspaces]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `back_and_forth` | bool | `false` | Selecting the active workspace returns to the previous one. |
| `cross_output_switch` | enum | `"focus"` | Choose `focus` to go to a named workspace on another screen or `pull` to bring it to the current screen. |
| `empty_above` | bool | `false` | Keep a leading empty workspace on dynamic outputs. |

## `[[workspace]]`

Use one entry for each workspace you want to customize. To keep a workspace called **Writing** with overlapping windows, use this entry.

```toml
[[workspace]]
name = "Writing"
layout.mode = "stacking"
```

Umbriel applies the [desktop layout](umbriel.md) first, then the display layout, a matching name and finally a matching position.

In Settings, choose **Inherit** for a workspace or scratchpad layout option to remove just that override. The other options keep their values.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `home_output` | string |  | Home monitor of a named workspace, by connector or monitor identity. |
| `index` | int |  | Select a current one-based position from 1 to 64. |
| `layout.client_maximize` | enum |  | Choose `"column"` or `"edges"` for a tiled or stacking window's own maximize request. |
| `layout.dwindle.new_toward_cursor` | bool |  | Open new windows on the pointer's side of the split. |
| `layout.dwindle.preserve_split` | bool |  | Keep split directions fixed. |
| `layout.extent_presets` | float array |  | Set extent-cycle fractions. |
| `layout.gap` | int |  | Set the window gap. |
| `layout.master.default_width_fraction` | float |  | Set the master-area fraction. |
| `layout.master.new_becomes_master` | bool |  | Give the master slot to new windows. |
| `layout.master.new_on_top` | bool |  | Place new stack windows at the top or bottom. |
| `layout.master.position` | enum |  | Place the master area left, right, or center. |
| `layout.mode` | enum |  | Use `"scrolling"`, `"dwindle"`, `"master"`, or `"stacking"`. |
| `layout.new_exits_fullscreen` | enum or array |  | Choose which arriving windows exit fullscreen. |
| `layout.scrolling.center_focused` | enum |  | Control when focus changes center a column. |
| `layout.scrolling.center_on_overview_select` | bool |  | Center the column picked in the overview. |
| `layout.scrolling.center_underfull_strip` | bool |  | Center or start-align an underfull strip. |
| `layout.scrolling.default_extent_fraction` | float |  | Set the initial scrolling-column extent. |
| `layout.stacking.drop_zone_actions.*` | enum |  | Choose `"region"`, `"maximize"`, or `"none"` for what each drop zone does with a dropped window. Defaults to `"region"`. |
| `layout.stacking.drop_zones` | bool |  | Enable edge and corner drag previews and placement in stacking. Defaults to `true`. |
| `layout.struts.{left,right,top,bottom}` | int |  | Reserve signed logical pixels at each edge. |
| `name` | string |  | Declare a named workspace. |
| `order` | int |  | Place of a named workspace in a monitor's list. |
| `output` | string |  | Restrict an `index` rule to a connector or monitor name. |
| `persistent` | bool |  | Keep a named workspace when it is empty (`true` by default). |

## `[overview]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_blur` | bool | `true` | Blur the desktop behind the overview. |
| `close_buttons` | bool | `true` | Show a close button on each card. |
| `right_button_pan` | bool | `false` | Also navigate the overview with a right-button drag. |
| `scroll_factor_horizontal` | float | `1.0` | Horizontal gesture and wheel sensitivity. |
| `scroll_factor_vertical` | float | `1.0` | Vertical gesture and wheel sensitivity. |
| `shortcut_keys` | string | `"1234567890"` | Preferred keys for shortcut badges. |
| `shortcuts` | bool | `true` | Show and accept keyboard shortcut badges. |
| `titles` | bool | `true` | Show each window's title along the bottom of its card. |
| `workspace_wallpaper` | bool | `true` | Show each output's background inside its workspace previews. |
| `zoom` | float | `0.5` | Workspace preview scale from 0.1 to 0.75. |

## `[overview.spread]`

These options apply to the grid of individual windows in the [window overview](../overview.md).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `all_outputs` | bool | `true` | Gather windows from every output onto the invoking one. `false` spreads each output's windows on that output. |
| `all_workspaces` | bool | `true` | Include every workspace. `false` includes only the active workspace on each output, with its pinned windows. |
| `workspace_strip` | bool | `true` | Show a live miniature of each of the output's workspaces along its edge. |

## `[overview.switcher]`

The [window switcher](../windows.md) runs in Umbriel. Configure it here instead of in the desktop's `[shell.window_switcher]` table.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `colorize_icons` | bool | `false` | Tint application icons. |
| `current_workspace_only` | bool | `false` | List only windows on the active workspace of each included monitor. |
| `mru` | bool | `false` | List the most recently used windows first. |
| `show_all_outputs` | bool | `true` | `false` lists only windows on the monitor where the switcher opens. |
| `show_app_icon` | bool | `true` | Show app icons over previews. |
| `show_caption` | bool | `true` | Show captions for windows. |
| `show_count` | bool | `true` | Show the selected position and total window count. |
| `style` | enum | `"carousel"` | Choose `carousel`, `compact`, `grid` or `icons`. |

## `[[scratchpad]]`

Give each [scratchpad](../scratchpads.md) a unique name. Umbriel reserves `default` for the scratchpad it provides when you define none. Once you define a scratchpad, specify a name in each [scratchpad action](actions.md#scratchpads).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `capture_launches` | bool | `true` | Collect newly launched windows in the scratchpad. |
| `hide_when_empty` | bool | `false` | Hide the scratchpad when its last window leaves. |
| `modal` | bool | `true` | Keep focus inside the open scratchpad. |
| `name` | string |  | Name used in scratchpad actions. |
| `spawn_when_empty` | string | `""` | Command to run when opening the empty scratchpad. |
| `sticky` | bool | `false` | Keep the scratchpad open when changing workspaces. |
