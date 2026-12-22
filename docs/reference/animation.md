---
section: Umbriel
config: umbriel
order: 11
icon: switcher
label: Motion and effects
---

# Motion and effects

Set the default timing once, then change individual events such as opening a window. For movement in panels, see [desktop animation](shell.md#shell-animation).

## `[animation]`

Settings lists the curves you define in `[animation.beziers]` and `[animation.springs]` alongside its presets. You can choose a named curve as the default or for a single event.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `curve` | string |  | Default easing curve. |
| `duration_ms` | int | `250` | Default duration for non-spring curves. |
| `enabled` | bool | `true` | Master switch for every transition. |

## Events

Each event except window dragging accepts `enabled`, `duration_ms` and `curve`. A spring curve determines its own duration.

| Table | Event |
| --- | --- |
| `[animation.windows_in]` | Window opening |
| `[animation.windows_out]` | Window closing |
| `[animation.windows_minimize]` | Floating window minimizing and restoring |
| `[animation.windows_move]` | Position during moves, reflow, maximize, and restore |
| `[animation.windows_resize]` | Size during the same changes |
| `[animation.windows_opacity]` | Focus changes to window-rule opacity and backdrop blur |
| `[animation.workspaces]` | Workspace switching |
| `[animation.overview]` | Overview opening, closing, and filmstrip movement |
| `[animation.scratchpad]` | Scratchpad show and hide, and its backdrop |
| `[animation.dialogs]` | Shade over a window while a modal dialog is attached to it |
| `[animation.border]` | Focus-border color |
| `[animation.dim_unfocused]` | Unfocused window dimming |
| `[animation.layers]` | Layer-shell map and unmap |
| `[animation.windows_drag]` | Drag physics |

Some events have extra keys. For example, `scale` under `[animation.windows_in]` sets how large a window starts.

| Event option | Events | What it controls |
| --- | --- | --- |
| `blur` | `scratchpad` | Blur the output behind a visible scratchpad. |
| `dim` | `scratchpad`, `dialogs`, `dim_unfocused` | Opacity of the dark shade, 0 to 1. |
| `effect` | All except `windows_minimize`, `windows_resize`, `windows_opacity`, `dialogs` and `windows_drag` | Name of an `animation` [effect preset](#effects-preset-name). |
| `scale` | `windows_in`, `windows_out`, `windows_minimize` | Window size at the small end of the animation, 0.1 to 1. |
| `style` | `windows_in`, `windows_out`, `workspaces` | Built-in movement, such as `popin`, `zoom`, `slide` or `fade` for windows. `workspaces` accepts `slide` or, with an `effect`, `reveal`. |
| `workspace_curve` | `overview` | Curve for moving between workspaces inside the overview. |

## `[animation.windows_drag]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `coupling` | float | `100.0` | Rigidity between neighbouring points. Low values make the sheet jelly-like. |
| `damping` | float | `6.5` | How fast the wobble decays. Low values keep the sheet springy. |
| `max_displacement_px` | float | `200.0` | Excursion cap in logical pixels. |
| `physics` | bool | `false` | Use spring motion while dragging a window. |
| `pointer_response` | float | `2.0` | How far a pointer motion loads the sheet. 0 keeps the window rigid. |
| `settle_after_pause_s` | float | `0.25` | Rendering pause after which the sheet snaps back to rest. Ordinary frames never trigger it at any refresh rate. |
| `stiffness` | float | `36.0` | How strongly each point of the sheet returns to rest. |

## `[effects]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `border` | string | `""` | Border preset or pool for the focused window, and for eligible unfocused windows allowed by `border_unfocused` or a window rule's `border_effect_unfocused`. |
| `border_unfocused` | bool | `false` | Draw the border effect on decorated, non-urgent, non-fullscreen windows without focus. Window rules can override this with the boolean `border_effect_unfocused`. |
| `cursor` | string | `""` | Cursor preset or pool, shared across outputs. |
| `in_capture` | bool | `false` | Include backdrop, window, screen, and cursor effects in screencopy and image-copy captures. Border effects always appear. Raw export-DMA-BUF is not advertised. Use screencopy or image-copy clients. |
| `max_fps` | int | `0` | Cap, 0 to 240, for frames drawn only because an effect animates. `0` follows each output's refresh rate. |
| `screen` | string | `""` | Screen preset or pool applied to every output. |
| `screen_cast` | string | `""` | Screen preset or pool that replaces `screen` on an output while a client captures that output whole, as a portal screen share does. Other outputs keep theirs. It reaches viewers only with `in_capture`. |
| `window` | string | `""` | Window preset or pool applied to every window. |

## `[effects.preset.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `animated` | bool |  | `false` freezes `umbriel_time` at zero. |
| `kind` | enum |  | `animation`, `border`, `window`, `backdrop`, `screen`, or `cursor`. |
| `light.intensity` | float |  | Light gain, 0 to 4. |
| `light.spread` | int |  | How far light from the ring spills, 1 to 256 logical pixels. Defining `[effects.preset.<name>.light]` enables light. |
| `light.threshold` | float |  | Brightness a ring pixel needs before it emits, 0 to 1. |
| `overlay` | string |  | A window preset drawn on the window while the border effect applies. |
| `padding` | int |  | Transparent space around the ring the effect may paint, 0 to 1024. |
| `palette` | bool |  | Supply `[colors]` accent and status colors to the program. |
| `radius` | int |  | Padding around the pointer (or retained motion path), 0 to 4096. `0` covers the output. |
| `shader` | string |  | Path to the GLSL source, at most 256 KiB. Without it the preset is inert. |
| `speed` | float |  | Multiplier on `umbriel_time`, 0 to 10. `0` holds `umbriel_time` at zero. |

## `[effects.pool.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `choose` | string array |  | Ordered names of presets of that kind. |
| `kind` | enum |  | `border`, `window`, `screen`, or `cursor`. |
| `selection` | enum | `"unused_first"` | `unused_first`, `round_robin`, or `random`. |
