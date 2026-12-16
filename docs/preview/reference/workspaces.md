---
section: Umbriel reference
config: umbriel
order: 3
icon: layers
label: Workspaces and overview
---

# Workspaces and overview

[Move between workspaces](../workspaces.md) using the overview. Choose how many workspaces belong to each screen in the [display settings](outputs.md).

## `[workspaces]`

| Key | What it controls |
| --- | --- |
| `back_and_forth` | Selecting the active workspace returns to the previous one. |
| `cross_output_switch` | Choose `focus` to go to a named workspace on another screen or `pull` to bring it to the current screen. |
| `empty_above` | Keep a leading empty workspace on dynamic outputs. |

## `[[workspace]]`

Use one entry for each workspace you want to customize. To keep a workspace called **Writing** with overlapping windows, use this entry.

```toml
[[workspace]]
name = "Writing"
layout.mode = "stacking"
```

Umbriel applies the [desktop layout](umbriel.md) first, then the display layout, a matching name and finally a matching position.

| Key | What it controls |
| --- | --- |
| `home_output` | Home monitor of a named workspace, by connector or monitor identity. |
| `index` | Select a current one-based position from 1 to 64. |
| `layout.client_maximize` | Choose `"column"` or `"edges"` for a tiled or stacking window's own maximize request. |
| `layout.dwindle.new_toward_cursor` | Open new windows on the pointer's side of the split. |
| `layout.dwindle.preserve_split` | Keep split directions fixed. |
| `layout.extent_presets` | Set extent-cycle fractions. |
| `layout.gap` | Set the window gap. |
| `layout.master.default_width_fraction` | Set the master-area fraction. |
| `layout.master.new_becomes_master` | Give the master slot to new windows. |
| `layout.master.new_on_top` | Place new stack windows at the top or bottom. |
| `layout.master.position` | Place the master area left, right, or center. |
| `layout.mode` | Use `"scrolling"`, `"dwindle"`, `"master"`, or `"stacking"`. |
| `layout.new_exits_fullscreen` | Choose which arriving windows exit fullscreen. |
| `layout.scrolling.center_focused` | Control when focus changes center a column. |
| `layout.scrolling.center_on_overview_select` | Center the column picked in the overview. |
| `layout.scrolling.center_underfull_strip` | Center or start-align an underfull strip. |
| `layout.scrolling.default_extent_fraction` | Set the initial scrolling-column extent. |
| `layout.stacking.drop_zone_actions.*` | Choose `"region"`, `"maximize"`, or `"none"` for what each drop zone does with a dropped window. Defaults to `"region"`. |
| `layout.stacking.drop_zones` | Enable edge and corner drag previews and placement in stacking. Defaults to `true`. |
| `layout.struts.{left,right,top,bottom}` | Reserve signed logical pixels at each edge. |
| `name` | Declare a named workspace. |
| `order` | Place of a named workspace in a monitor's list. |
| `output` | Restrict an `index` rule to a connector or monitor name. |
| `persistent` | Keep a named workspace when it is empty (`true` by default). |

## `[overview]`

| Key | What it controls |
| --- | --- |
| `background_blur` | Blur the desktop behind the overview. |
| `close_buttons` | Show a close button on each card. |
| `right_button_pan` | Also navigate the overview with a right-button drag. |
| `scroll_factor_horizontal` | Horizontal gesture and wheel sensitivity. |
| `scroll_factor_vertical` | Vertical gesture and wheel sensitivity. |
| `shortcut_keys` | Preferred keys for shortcut badges. |
| `shortcuts` | Show and accept keyboard shortcut badges. |
| `titles` | Show each window's title along the bottom of its card. |
| `workspace_wallpaper` | Show each output's background inside its workspace previews. |
| `zoom` | Workspace preview scale from 0.1 to 0.75. |

## `[overview.spread]`

These options apply to the grid of individual windows in the [window overview](../overview.md).

| Key | What it controls |
| --- | --- |
| `all_outputs` | Gather windows from every output onto the invoking one. `false` spreads each output's windows on that output. |
| `all_workspaces` | Include every workspace. `false` includes only the active workspace on each output, with its pinned windows. |
| `workspace_strip` | Show a live miniature of each of the output's workspaces along its edge. |

## `[[scratchpad]]`

Give each [scratchpad](../scratchpads.md) its own name.

| Key | What it controls |
| --- | --- |
| `capture_launches` | Collect newly launched windows in the scratchpad. |
| `hide_when_empty` | Hide the scratchpad when its last window leaves. |
| `modal` | Keep focus inside the open scratchpad. |
| `name` | Name used in scratchpad actions. |
| `spawn_when_empty` | Command to run when opening the empty scratchpad. |
| `sticky` | Keep the scratchpad open when changing workspaces. |
