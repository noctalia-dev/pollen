---
section: Umbriel reference
config: umbriel
order: 9
icon: window
label: Title bars and tabs
---

# Title bars and tabs

[Title bars](../organize.md) let you move windows and use window buttons. Tab bars let you switch between windows in the same space.

## `[appearance.title_bar]`

| Key | What it controls |
| --- | --- |
| `button_background` | Draw colored button backgrounds. `false` leaves only the symbols. |
| `button_corner_radius` | Button corner radius, 0 to 100. `-1` follows the window's `corner_radius`. Large values make circles. |
| `button_gap` | Space between buttons, 0 to 100. |
| `button_glyph` | Show button symbols `always`, on `hover` or `never`. |
| `button_glyph_size` | Symbol size in logical pixels, 1 to 128. `-1` is half the button. |
| `button_glyph_stroke` | Symbol line width, 0.5 to 16. `-1` is a twelfth of the button. |
| `button_padding` | Space between the buttons and the bar's edge, 0 to 100. `-1` matches the space above the buttons. |
| `button_position` | `"left"` or `"right"`. |
| `button_size` | Button size in logical pixels, 1 to `height`. `-1` derives it from `height`. |
| `buttons` | Buttons from the title outward. The last sits at the edge. Each may appear once. `[]` for none. |
| `font` | Pango font description. |
| `height` | Bar height in logical pixels, 16 to 128. |
| `mode` | Choose `off`, `negotiated`, `on` or `forced`. Use `forced` to show a title bar even if the app asks to draw its own. |
| `title_align` | `"left"`, `"center"`, or `"right"`. Centered titles move aside only as far as needed to clear the buttons. |

## `[colors.title_bar]`

| Key | What it controls |
| --- | --- |
| `background` | Bar background of the focused and other windows. |
| `background_unfocused` | Bar background of the focused and other windows. |
| `close` | Button backgrounds. |
| `close_glyph` | Button symbols at rest. |
| `close_glyph_hover` | Button symbols while hovered or pressed. |
| `maximize` | Button backgrounds. |
| `maximize_glyph` | Button symbols at rest. |
| `maximize_glyph_hover` | Button symbols while hovered or pressed. |
| `minimize` | Button backgrounds. |
| `minimize_glyph` | Button symbols at rest. |
| `minimize_glyph_hover` | Button symbols while hovered or pressed. |
| `text` | Title text of the focused and other windows. |
| `text_unfocused` | Title text of the focused and other windows. |

## `[appearance.tab_bar]`

| Key | What it controls |
| --- | --- |
| `corner_radius` | Slot corner radius. `-1` follows `corner_radius`. |
| `font` | Title font as a Pango description, such as `"Inter Bold 9"`. |
| `gap` | Space between the bar and its window, from 0 to 500. `-1` follows the layout `gap`. |
| `height` | Thickness of the tab bar in logical pixels, from `2` to `400`. On the left or right, this sets the width. |
| `hide_when_single` | Draw no bar, and reserve no space, while a tab group holds one window. It stays a group, so the next window to join becomes a tab. |
| `max_tabs` | Slots the bar shows at once, from 0 to 64. `0` shows every tab. |
| `overflow` | What a bar does with more tabs than `max_tabs`. `"scroll"` keeps the slots at their size and shows a run of tabs that follows the active one, with a `‹` and a `›` button at the ends that select the previous and next tab. `"shrink"` narrows the slots until every tab fits. |
| `padding` | Space a title keeps from either end of its slot. |
| `position` | Place the tab bar at the `top`, `bottom`, `left` or `right` of the group. |
| `style` | `"titles"` shows each tab's title in its slot. `"indicator"` draws the slots alone. Pair it with a small `height` for a thin strip. |
| `tab_gap` | Space between neighbouring slots. |
| `title_align` | `"left"`, `"center"`, or `"right"` within the slot. |
| `title_format` | Slot label. `{title}`, `{app_id}`, and `{index}` (from 1) are replaced. A window without a title shows its app id. |
| `visible` | Draw bars. `false` hides the bar of every group that has not shown its own with `column-show-tab-bar` or `column-toggle-tab-bar`. The tabs take its space and keep working from the keyboard. Those actions hide or show one group's bar whatever this says. |

## `[colors.tab_bar]`

| Key | What it controls |
| --- | --- |
| `active` | The active tab's slot in the focused column. |
| `active_text` | Its title. |
| `active_unfocused` | The active tab's slot in any other column. |
| `active_unfocused_text` | Its title. |
| `background` | Slots of tabs that are neither active nor urgent. |
| `text` | Their titles. |
| `urgent` | The slot of a hidden tab that asks for attention. |
| `urgent_text` | Its title. |
