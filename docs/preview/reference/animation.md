---
section: Umbriel reference
config: umbriel
order: 11
icon: switcher
label: Motion and effects
---

# Motion and effects

Set the default timing once, then change individual events such as opening a window. For movement in panels, see [desktop animation](shell.md#shell-animation).

## `[animation]`

| Key | What it controls |
| --- | --- |
| `curve` | Default easing curve. |
| `duration_ms` | Default duration for non-spring curves. |
| `enabled` | Master switch for every transition. |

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

## `[animation.windows_drag]`

| Key | What it controls |
| --- | --- |
| `coupling` | Rigidity between neighbouring points. Low values make the sheet jelly-like. |
| `damping` | How fast the wobble decays. Low values keep the sheet springy. |
| `max_displacement_px` | Excursion cap in logical pixels. |
| `physics` | Use spring motion while dragging a window. |
| `pointer_response` | How far a pointer motion loads the sheet. 0 keeps the window rigid. |
| `settle_after_pause_s` | Rendering pause after which the sheet snaps back to rest. Ordinary frames never trigger it at any refresh rate. |
| `stiffness` | How strongly each point of the sheet returns to rest. |

## `[effects]`

| Key | What it controls |
| --- | --- |
| `border` | Border preset or pool for the focused window, and for eligible unfocused windows allowed by `border_unfocused` or a window rule's `border_effect_unfocused`. |
| `border_unfocused` | Draw the border effect on decorated, non-urgent, non-fullscreen windows without focus. Window rules can override this with the boolean `border_effect_unfocused`. |
| `cursor` | Cursor preset or pool, shared across outputs. |
| `in_capture` | Include backdrop, window, screen, and cursor effects in screencopy and image-copy captures. Border effects always appear. Raw export-DMA-BUF is not advertised. Use screencopy or image-copy clients. |
| `max_fps` | Cap, 0 to 240, for frames drawn only because an effect animates. `0` follows each output's refresh rate. |
| `screen` | Screen preset or pool applied to every output. |
| `screen_cast` | Screen preset or pool that replaces `screen` on an output while a client captures that output whole, as a portal screen share does. Other outputs keep theirs. It reaches viewers only with `in_capture`. |
| `window` | Window preset or pool applied to every window. |

## `[effects.preset.<name>]`

| Key | What it controls |
| --- | --- |
| `animated` | `false` freezes `umbriel_time` at zero. |
| `kind` | `animation`, `border`, `window`, `backdrop`, `screen`, or `cursor`. |
| `light.intensity` | Light gain, 0 to 4. |
| `light.spread` | How far light from the ring spills, 1 to 256 logical pixels. Defining `[effects.preset.<name>.light]` enables light. |
| `light.threshold` | Brightness a ring pixel needs before it emits, 0 to 1. |
| `overlay` | A window preset drawn on the window while the border effect applies. |
| `padding` | Transparent space around the ring the effect may paint, 0 to 1024. |
| `palette` | Supply `[colors]` accent and status colors to the program. |
| `radius` | Padding around the pointer (or retained motion path), 0 to 4096. `0` covers the output. |
| `shader` | Path to the GLSL source, at most 256 KiB. Without it the preset is inert. |
| `speed` | Multiplier on `umbriel_time`, 0 to 10. `0` holds `umbriel_time` at zero. |

## `[effects.pool.<name>]`

| Key | What it controls |
| --- | --- |
| `choose` | Ordered names of presets of that kind. |
| `kind` | `border`, `window`, `screen`, or `cursor`. |
| `selection` | `unused_first`, `round_robin`, or `random`. |
