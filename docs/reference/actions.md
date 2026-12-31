---
section: Umbriel
config: umbriel
order: 12
icon: keyboard
label: Actions
---

# Actions for global shortcuts

Use an action as the value of a [keyboard shortcut or hot corner](shortcuts.md). For example, `"Mod+Q" = "window-close"` under `[keybinds]` closes the active window. You can also run actions with `umbriel msg`. Use `umbriel msg --help` for the full list or see [IPC](umbriel-ipc.md#actions) to send actions from a program.

## Find the names to use

Run these commands in a terminal to look up names and IDs for your bindings. The commands return JSON, which scripts can read directly.

| Command | What it lists |
| --- | --- |
| `umbriel windows --json` | Open windows and their IDs |
| `umbriel focused-window --json` | Details of the active window |
| `umbriel workspaces --json` | Workspaces and their screens |
| `umbriel outputs --json` | Connected displays |

## Reading the list

Replace text in angle brackets with the value you want. Square brackets around an argument mean it’s optional.

In a binding, quote a name that contains spaces, as in `"Mod+W" = "workspace-switch 'My web'"`. On the command line, pass each word as a separate argument. For `spawn` and `spawn-floating`, pass a shell command that needs quoting as one argument. In a binding, the rest of the string goes to the shell unchanged.

## Arguments

| Argument | Meaning |
| --- | --- |
| `<cmd...>` | A command to run through the shell, for example `spawn kitty`. |
| `<name>` | Submap to enter. `submap reset` leaves one level. |
| `<name> [--create] [--pull] \| --index <1-64> [--output <output>]` | Global workspace name (with `--create` to create on demand or `--pull` to pull to the focused output. A bare number is always a name, never a position), or `--index <1-64>` for a 1-based position on the focused or `--output` output. |
| `<output>` | Connector or monitor name from `umbriel outputs`. |
| `<window-id>` | Window id from `umbriel windows`. |
| `[<window-id>]` | The same id. The bare action targets the focused window. |
| `[<output>]` | Connector or monitor name. Bare `dpms-off` and `dpms-on` target every configured output. |
| `[<scratchpad>]` | Scratchpad name. The bare form selects the implicit `default` scratchpad, which exists only when no named scratchpads are configured. |
| `<fraction>` | `0.1` to `4.0` of the column extent (above `1.0` spans several viewports, scrolling only), or `0.1` to `1.0` of the usable area for a floating window. |
| `<delta>` | Signed `-0.9` to `0.9`. The result clamps to `0.1` and to the layout's ceiling (`4.0` for scrolling columns, `1.0` otherwise). |
| `<nits> [--output <output>]` | SDR reference white in cd/m2, `80` to `1000`. Add `--output <output>` to select one output, otherwise the preferred output. |
| `<scrolling\|dwindle\|master\|stacking\|toggle [mode1 mode2 ...]>` | Layout mode for `workspace-set-layout`. `toggle` cycles scrolling, dwindle, master, stacking. `toggle mode1 mode2 ...` cycles only the listed modes (two or more, each once) in order, switching to the first from an unlisted mode, as in `toggle scrolling master`. |
| `<scrolling\|dwindle\|master>` | Temporary layout template for `workspace-arrange`. Stacking is not a valid template. |
| `<normal\|tabbed>` | Choose stacked rows or tabs for `column-set-display`. |
| `<index>` | Tab position for `column-focus-tab`, counted from `1` within the focused tab group. Negative counts back from the last tab, `-1`. |
| `[spread]` | Use the window overview with `overview-open` or `overview-toggle`. |
| `[skip-confirmation]` | Skip the confirmation prompt for `session-quit`. |
| `<anchor> <x> <y> [--window <window-id>]` | For `window-move-to`, choose an anchor and two offsets in logical pixels. Right and bottom anchors measure inward from those edges. |
| `<delta-x> <delta-y> [--window <window-id>]` | For `window-move-by`, give horizontal and vertical offsets from the current position in logical pixels. |
| `<dx> <dy>` | `window-move-split` only: signed fractions of the usable width and height, each `-0.9` to `0.9`, right and down positive; `0` skips that axis |
| `<opacity\|reset> [--window <window-id>]` | `window-set-opacity` only: opacity in `0.0` to `1.0`, or `reset` to return to the window rules. The value overrides window rules until reset or the window closes |
| `<delta> [--window <window-id>]` | `window-modify-opacity` only: signed non-zero opacity change in `-1.0` to `1.0`, clamped to `0.0`..`1.0` |

Effect `set` and `cycle` take the preset or pool name as a word and the target as `--window <window-id>` (window, backdrop, and border effects) or `--output <output>` (screen effects). For example, `effect-screen-set cinema --output vendor/panel` selects `cinema` on output `vendor/panel`, and `effect-window-cycle --window <window-id>` cycles that window's current pool. Omit the target for the focused window or preferred output. Cursor actions take no target. `off` is accepted only by `set`.

Named `set` and successful `cycle` create a runtime override and clear suppression. `set off` and `toggle` suppress without forgetting the selected member; `reset` clears the override, suppression, and history, then resolves configuration. An unnamed cycle needs an underlying pool; an empty pool cannot cycle. See [Effects](animation.md#effects) for presets and pools.

## Apps

| Action | Meaning |
| --- | --- |
| `spawn <cmd...>` | Run a command with a launch activation token |
| `spawn-floating <cmd...>` | Run a command whose first window opens floating |

## Screencasting

In the [share picker](portal.md#change-the-source), select one screen or window and enable **Allow changing the source with Umbriel actions**. These actions change the source without interrupting the stream. Other shares stay fixed.

The first set or follow action during an active share opens an Umbriel confirmation panel. Enter, or repeat a target-changing action, to approve it. Any other key or pointer click dismisses the panel and cancels only that pending action. A later action asks again. Once approved, target changes are immediate until the share ends. Set [`screencast.disable_dynamic_confirmation`](configuration.md#screencast) to `true` to skip this protection.

Changing a window stream to an output, or an output stream to a window, is supported. Follow mode lasts only for the active portal session. Be careful with window following because focusing a private window immediately shares it.

| Action | Meaning |
| --- | --- |
| `screencast-clear` | Pause the screencast and stop following |
| `screencast-follow-output` | Follow the focused output |
| `screencast-follow-stop` | Stop following and keep the current target |
| `screencast-follow-window` | Follow the focused window |
| `screencast-set-output [<output>]` | Share the focused output, or the selected output |
| `screencast-set-window [<window-id>]` | Share the focused window, or the selected window |

## Screenshots

While Pollen Desktop is running, these follow your [screenshot settings](../screenshots.md). `--pipe` sends the PNG to your command instead.

| Action | Meaning |
| --- | --- |
| `screenshot-all [<options>]` | Capture all enabled outputs in one image |
| `screenshot-output [<output>] [<options>]` | Capture the focused or named output |
| `screenshot-region [<options>]` | Select a region of the desktop |
| `screenshot-window [<options>]` | Capture the focused window |

Options apply to that screenshot only. Anything you leave out follows your settings. Each switch also has a `--no-` form, such as `--no-copy-to-clipboard`.

| Option | Effect | Without a shell |
| --- | --- | --- |
| `--pick` | Click the output to capture, if you have more than one. Only for `screenshot-output` without a name | Works |
| `--freeze-screen` | Freeze the screen while you select. For regions and `--pick` | Works |
| `--confirm-region` | Wait for confirmation after you select a region | Works |
| `--save-to-file`, `--copy-to-clipboard` | Choose where the screenshot goes | Works |
| `--directory <dir>` | Save in another directory. In a keybind, use an absolute path or start with `~/` | Works |
| `--pipe <command>` | Send the PNG to a command and nowhere else | Works |
| `--annotate` | Open the shell's editor | Error |
| `--skip-annotate-on-copy-save` | Skip the editor after Ctrl+C or Ctrl+S in a region selection | Error |
| `--remember-last-region` | Start from the last region you selected | Error |
| `--show-cursor` | Include the pointer | Error |
| `--format <png\|jpeg\|webp\|jxl>`, `--quality <1-100>` | Choose the image format and quality | Error |
| `--filename-pattern <pattern>`, `--append-mode-suffix` | Name the file | Error |
| `--pipe-to-command`, `--pipe-command <command>` | Run the shell's screenshot command on the finished image | Error |

The options marked **Error** need a desktop shell that supports them. Pollen Desktop uses version 1 of the screenshot interface, so it cannot receive version 2 options such as `--annotate`. For those options, use [Pollen’s screenshot controls](../screenshots.md) instead. Combine `--pipe` only with `--pick`, `--freeze-screen` or `--confirm-region`.

## Focus

| Action | Meaning |
| --- | --- |
| `column-focus-first` | Focus the first column in the workspace |
| `column-focus-last` | Focus the last column in the workspace |
| `column-focus-tab <index>` | Focus a tab of the focused tab group by its position |
| `column-focus-tab-next` | Focus the next tab in the focused tab group |
| `column-focus-tab-previous` | Focus the previous tab in the focused tab group |
| `output-focus-down` | Focus the output below |
| `output-focus-left` | Focus the output to the left |
| `output-focus-next` | Focus the next output, wrapping around |
| `output-focus-previous` | Focus the previous output, wrapping around |
| `output-focus-right` | Focus the output to the right |
| `output-focus-up` | Focus the output above |
| `window-focus <window-id>` | Focus a window, revealing it from a hidden scratchpad |
| `window-focus-down` | Focus the window below |
| `window-focus-last` | Focus the previously focused window |
| `window-focus-left` | Focus the window to the left |
| `window-focus-next` | Focus the next window in layout order |
| `window-focus-or-output-down` | Focus down, or the output below at the edge |
| `window-focus-or-output-left` | Focus left, or the output left at the edge |
| `window-focus-or-output-right` | Focus right, or the output right at the edge |
| `window-focus-or-output-up` | Focus up, or the output above at the edge |
| `window-focus-or-workspace-down` | Focus down, or the next workspace at the edge |
| `window-focus-or-workspace-up` | Focus up, or the previous workspace at the edge |
| `window-focus-previous` | Focus the previous window in layout order |
| `window-focus-right` | Focus the window to the right |
| `window-focus-switch-floating` | Focus the last window of the opposite floating state |
| `window-focus-up` | Focus the window above |
| `window-focus-warp <window-id>` | Focus or reveal a window and warp the cursor to it |
| `workspace-focus-last` | Focus the previously active workspace |

Directional focus follows the layout's navigation when a tiled window has focus. When a floating window has focus, it searches a 90-degree sector from that window's center and picks the nearest eligible floating window by straight-line distance between centers. Exact diagonals count as left or right, and workspace order breaks distance ties. Use `window-focus-switch-floating` to switch between tiled and floating windows.

If there is no target in the requested direction, the plain directional actions leave focus in place. The `window-focus-or-output-*` and `window-focus-or-workspace-*` actions try the same search before moving to another output or workspace.

## Move & size

| Action | Meaning |
| --- | --- |
| `column-center` | Center the focused column in the viewport |
| `column-move-left` | Move the focused column one position left |
| `column-move-right` | Move the focused column one position right |
| `column-move-to-first` | Move the focused column to the first position |
| `column-move-to-last` | Move the focused column to the last position |
| `column-move-to-output-down` | Move the focused column to the output below |
| `column-move-to-output-left` | Move the focused column to the output left |
| `column-move-to-output-right` | Move the focused column to the output right |
| `column-move-to-output-up` | Move the focused column to the output above |
| `layout-master-count-decrease` | Demote the last master window to the stack |
| `layout-master-count-increase` | Promote the first stack window to master |
| `layout-scroll-down` | Scroll the strip toward its end |
| `layout-scroll-drag` | Pan the strip while the bound button is held |
| `layout-scroll-left` | Scroll the strip toward its start |
| `layout-scroll-right` | Scroll the strip toward its end |
| `layout-scroll-up` | Scroll the strip toward its start |
| `layout-toggle-split` | Toggle the focused tile's dwindle split direction |
| `window-center` | Center the focused floating window on its output |
| `window-consume-from-left` | Pull the left column's window into the focused column |
| `window-consume-from-right` | Pull the right column's window into the focused column |
| `window-consume-left` | Stack the focused window into the column left |
| `window-consume-or-expel-left` | Split the window out, or stack it into the column left |
| `window-consume-or-expel-right` | Split the window out, or stack it into the column right |
| `window-consume-right` | Stack the focused window into the column right |
| `window-cycle-primary-extent` | Cycle the focused area's primary extent through presets |
| `window-cycle-primary-extent-back` | Cycle the primary extent presets in reverse |
| `window-cycle-secondary-extent` | Cycle the focused area's secondary extent through presets |
| `window-cycle-secondary-extent-back` | Cycle the secondary extent presets in reverse |
| `window-modify-height-down <delta>` | Resize the focused window from its bottom edge |
| `window-modify-height-up <delta>` | Resize the focused window from its top edge |
| `window-modify-primary-extent <delta>` | Change the focused area's primary extent by a fraction |
| `window-modify-secondary-extent <delta>` | Change the focused area's secondary extent by a fraction |
| `window-modify-width-left <delta>` | Resize the focused column from its left edge |
| `window-modify-width-right <delta>` | Resize the focused column from its right edge |
| `window-move-by <delta-x> <delta-y> [--window <window-id>]` | Move the floating window by logical pixels |
| `window-move-down` | Move down in its column, or a float to the bottom edge |
| `window-move-drag` | Move the window under the pointer with the held button |
| `window-move-left` | Move the focused window left, or a float to the left edge |
| `window-move-or-output-down` | Move down, or the column to the output below |
| `window-move-or-output-left` | Move the column left, or to the output left |
| `window-move-or-output-right` | Move the column right, or to the output right |
| `window-move-or-output-up` | Move up, or the column to the output above |
| `window-move-or-workspace-down` | Move down, or to the next workspace at the edge |
| `window-move-or-workspace-up` | Move up, or to the previous workspace at the edge |
| `window-move-right` | Move the focused window right, or a float to the right edge |
| `window-move-split <dx> <dy>` | Move a divider beside the focused tile by a fraction |
| `window-move-to <anchor> <x> <y> [--window <window-id>]` | Move the floating window to an anchored position |
| `window-move-to-output-down` | Move the focused window to the output below |
| `window-move-to-output-left` | Move the focused window to the output left |
| `window-move-to-output-next` | Move the focused window to the next output |
| `window-move-to-output-previous` | Move the focused window to the previous output |
| `window-move-to-output-right` | Move the focused window to the output right |
| `window-move-to-output-up` | Move the focused window to the output above |
| `window-move-up` | Move up in its column, or a float to the top edge |
| `window-resize-drag` | Resize the window under the pointer with the held button |
| `window-set-primary-extent <fraction>` | Set the focused area's primary extent fraction |
| `window-set-secondary-extent <fraction>` | Set the focused area's secondary extent fraction |
| `window-set-region <left\|right\|top\|bottom\|top_left\|top_right\|bottom_left\|bottom_right>` | Place the stacking window in a half or quarter |
| `window-clear-region` | Restore the window's normal position and size |
| `window-swap-down` | Swap with the window below |
| `window-swap-left` | Swap with the window to the left |
| `window-swap-next` | Swap with the next window in layout order |
| `window-swap-previous` | Swap with the previous window in layout order |
| `window-swap-right` | Swap with the window to the right |
| `window-swap-up` | Swap with the window above |

`window-move-split` takes signed fractions of the usable width and height: negative is left/up, positive is right/down, and zero skips that axis. The numbers say where the divider goes, so the focused window grows or shrinks depending on which side of it the divider lies. It moves the shared divider on the requested side of the focused tile, or the opposite divider in the same direction if there is none on the requested side. The divider stops at the layout's size limits. An axis without a shared divider does nothing, as does the whole action for floating or fullscreen focus. In centered master, the other master edge moves too, keeping the master centered.

```toml
[keybinds]
"Mod+Ctrl+Left" = "window-move-split -0.02 0"
"Mod+Ctrl+Down" = "window-move-split 0 0.02"
"Mod+Ctrl+Up" = "window-move-split 0 -0.02"
"Mod+Ctrl+Right" = "window-move-split 0.02 0"
```

## Windows

`window-toggle-floating` requires a tiling layout. Windows in a stacking layout already float and cannot be tiled individually.

| Action | Meaning |
| --- | --- |
| `column-hide-tab-bar` | Hide the focused tab group's bar; its tabs take the space |
| `column-move-tab-next` | Move the focused tab one place later among its tabs |
| `column-move-tab-previous` | Move the focused tab one place earlier among its tabs |
| `column-set-display <normal\|tabbed>` | Show the rows around the focused window as tabs or stacked |
| `column-show-tab-bar` | Show the focused tab group's bar |
| `column-toggle-tab-bar` | Show or hide the focused tab group's bar |
| `column-toggle-tabbed` | Tab the rows around the focused window, or stack its tabs |
| `window-close [<window-id>]` | Close the focused window, or the given window |
| `window-kill [<window-id>]` | Forcefully close the focused or given window's client |
| `window-minimize [<window-id>]` | Minimize the focused floating window, or the given window |
| `window-modify-opacity <delta> [--window <window-id>]` | Adjust the window's opacity by a signed delta |
| `window-restore-minimized` | Restore the latest minimized window on this workspace |
| `window-set-opacity <opacity\|reset> [--window <window-id>]` | Set the window's opacity or reset it to default |
| `window-toggle-floating [<window-id>]` | Float or tile the focused window, or the given window |
| `window-toggle-fullscreen` | Toggle fullscreen or exit a window covering the focus |
| `window-toggle-maximize` | Toggle maximize for the focused window |
| `window-toggle-maximize-to-edges` | Toggle maximize without gaps, struts, or borders |
| `window-toggle-pinned` | Pin the focused window above other windows |
| `window-toggle-windowed-fullscreen` | Tell the window it is fullscreen while it keeps its size |

`window-kill` can lose unsaved changes and close other windows from the same client. Try `window-close` first.

## Scratchpad

See [scratchpads](../scratchpads.md) to set up a named scratchpad and bring it to another display.

| Action | Meaning |
| --- | --- |
| `scratchpad-focus-next [<scratchpad>]` | Focus the next visible scratchpad window |
| `scratchpad-toggle [<scratchpad>]` | Show or hide the selected scratchpad windows |
| `scratchpad-window-cycle [<scratchpad>]` | Show the next scratchpad window, or hide the scratchpad |
| `scratchpad-window-cycle-previous [<scratchpad>]` | Show the previous scratchpad window, or hide the scratchpad |
| `scratchpad-window-show-next [<scratchpad>]` | Show only the next scratchpad window |
| `scratchpad-window-show-previous [<scratchpad>]` | Show only the previous scratchpad window |
| `window-move-to-scratchpad [<scratchpad>]` | Move the focused window into a scratchpad |
| `window-restore-from-scratchpad [<scratchpad>]` | Return a scratchpad window to its saved workspace |
| `window-toggle-scratchpad [<scratchpad>]` | Move the focused window to or from a scratchpad |

## Workspaces

| Action | Meaning |
| --- | --- |
| `column-move-to-workspace <name> [--create] \| --index <1-64> [--output <output>]` | Move the focused column to the selected workspace |
| `column-move-to-workspace-next` | Move the focused column to the next workspace |
| `column-move-to-workspace-previous` | Move the focused column to the previous workspace |
| `window-move-to-workspace <name> [--create] \| --index <1-64> [--output <output>]` | Move the focused window to the selected workspace |
| `window-move-to-workspace-next` | Move the focused window to the next workspace |
| `window-move-to-workspace-previous` | Move the focused window to the previous workspace |
| `window-move-to-workspace-silent <name> [--create] \| --index <1-64> [--output <output>]` | Move the focused window to the selected workspace silently |
| `window-move-to-workspace-silent-next` | Move the focused window to the next workspace silently |
| `window-move-to-workspace-silent-previous` | Move the focused window to the previous workspace silently |
| `workspace-arrange <scrolling\|dwindle\|master>` | Arrange stacking windows with a temporary layout |
| `workspace-move-down` | Move the focused workspace down the list |
| `workspace-move-to-output <destination> [<name> \| --index <1-64> [--output <output>]]` | Move the active or selected workspace to an output |
| `workspace-move-to-output-down` | Move the workspace to the output below |
| `workspace-move-to-output-left` | Move the workspace to the output left |
| `workspace-move-to-output-next` | Move the workspace to the next output |
| `workspace-move-to-output-previous` | Move the workspace to the previous output |
| `workspace-move-to-output-right` | Move the workspace to the output right |
| `workspace-move-to-output-up` | Move the workspace to the output above |
| `workspace-move-up` | Move the focused workspace up the list |
| `workspace-next` | Switch to the next workspace on this output |
| `workspace-previous` | Switch to the previous workspace on this output |
| `workspace-return-home [<name> \| --index <1-64> [--output <output>] \| --all]` | Return a moved workspace to its home output |
| `workspace-set-layout <scrolling\|dwindle\|master\|stacking\|toggle [mode1 mode2 ...]>` | Set the active workspace's layout mode |
| `workspace-swap <name> \| --index <1-64> [--output <output>]` | Swap the active workspace's windows with the selected one |
| `workspace-swap-active-output-down` | Swap active workspace windows with the output below |
| `workspace-swap-active-output-left` | Swap active workspace windows with the output left |
| `workspace-swap-active-output-next` | Swap active workspace windows with the next output |
| `workspace-swap-active-output-previous` | Swap active workspace windows with the previous output |
| `workspace-swap-active-output-right` | Swap active workspace windows with the output right |
| `workspace-swap-active-output-up` | Swap active workspace windows with the output above |
| `workspace-switch <name> [--create] [--pull] \| --index <1-64> [--output <output>]` | Switch to the selected workspace |
| `workspace-toggle-show-desktop` | Minimize or restore the workspace's floating windows |

## Overview

Use `umbriel msg window-switcher-cycle` to open the switcher from a script. Omit the scope to use [your settings](workspaces.md#overview-switcher). `all` includes every window, `output` limits the list to one monitor, `workspace` shows the active workspace of each monitor, and `current` shows only the active workspace on the invoking monitor.

| Action | Meaning |
| --- | --- |
| `overview-close` | Close the workspace overview or window spread |
| `overview-open [spread]` | Open the workspace overview, or the window spread |
| `overview-toggle [spread]` | Open or close the workspace overview, or the window spread |
| `window-switcher-open` | Open the window switcher |
| `window-switcher-cycle [all\|output\|workspace\|current] [reverse]` | Step through windows in the switcher |
| `window-switcher-hold [all\|output\|workspace\|current] [reverse]` | Step through windows and select on modifier release |
| `window-switcher-close` | Cancel the window switcher |

## System

| Action | Meaning |
| --- | --- |
| `cheatsheet-close` | Hide the keybind cheatsheet |
| `cheatsheet-open` | Show the keybind cheatsheet |
| `cheatsheet-toggle` | Show or hide the keybind cheatsheet |
| `config-reload` | Reload the configuration file |
| `cursor-hide` | Hide the cursor until pointer activity |
| `cursor-show` | Show the cursor and restart its inactivity timeout |
| `dpms-off [<output>]` | Power off one output, or every output when bare |
| `dpms-on [<output>]` | Power on one output, or every output when bare |
| `dwell-click-cancel-drag` | Cancel an active dwell drag |
| `dwell-click-set-mode <left\|right\|middle\|double\|drag>` | Set the dwell click mode |
| `dwell-click-toggle` | Enable or disable dwell clicking |
| `dwell-click-toggle-lock` | Lock or unlock the current dwell click mode |
| `effect-backdrop-cycle [<pool>] [--window <window-id>]` | Cycle the current or named backdrop pool |
| `effect-backdrop-reset [<window-id>]` | Clear runtime state and resolve configuration |
| `effect-backdrop-set <name> [--window <window-id>]` | Select a backdrop preset/pool, or suppress with off |
| `effect-backdrop-toggle [<window-id>]` | Toggle backdrop-slot suppression |
| `effect-border-cycle [<pool>] [--window <window-id>]` | Cycle the current or named border pool |
| `effect-border-reset [<window-id>]` | Clear runtime state and resolve configuration |
| `effect-border-set <name> [--window <window-id>]` | Select a border preset/pool, or suppress with off |
| `effect-border-toggle [<window-id>]` | Toggle border-slot suppression |
| `effect-cursor-cycle [<pool>]` | Cycle the current or named cursor pool |
| `effect-cursor-reset` | Clear runtime state and resolve configuration |
| `effect-cursor-set <name>` | Select a cursor preset/pool, or suppress with off |
| `effect-cursor-toggle` | Toggle cursor-slot suppression |
| `effect-screen-cycle [<pool>] [--output <output>]` | Cycle the current or named screen pool |
| `effect-screen-reset [<output>]` | Clear runtime state and resolve configuration |
| `effect-screen-set <name> [--output <output>]` | Select a screen preset/pool, or suppress with off |
| `effect-screen-toggle [<output>]` | Toggle screen-slot suppression |
| `effect-window-cycle [<pool>] [--window <window-id>]` | Cycle the current or named window pool |
| `effect-window-reset [<window-id>]` | Clear runtime state and resolve configuration |
| `effect-window-set <name> [--window <window-id>]` | Select a window preset/pool, or suppress with off |
| `effect-window-toggle [<window-id>]` | Toggle window-slot suppression |
| `keyboard-layout-next` | Switch one keyboard to its next configured layout |
| `keyboard-layout-set <index>` | Select a keyboard layout by its position |
| `output-disable <output>` | Remove an output from the desktop |
| `output-enable <output>` | Add an output to the desktop |
| `output-sdr-white <nits> [--output <output>]` | Set an output's live SDR reference white in cd/m2 |
| `output-toggle <output>` | Add or remove an output from the desktop |
| `session-lock` | Lock the session with pollen-greeter |
| `session-quit [skip-confirmation]` | Quit the session, confirming first unless told to skip |
| `shortcuts-inhibit-toggle` | Toggle shortcuts inhibition for the focused surface |
| `submap <name>` | Enter a submap layer, or leave one with 'reset' |
| `zoom-in` | Magnify the output under the pointer one step |
| `zoom-out` | Zoom the output under the pointer out one step |
| `zoom-reset` | Unzoom the output under the pointer |
