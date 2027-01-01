---
section: Umbriel
config: umbriel
order: 9
icon: window
---

# Title bars and tabs

[Title bars](../../organize.md) let you move windows and use window buttons. Tab bars let you switch between windows in the same space.

## `[appearance.title_bar]`

Settings, Welcome and Luciole show their own buttons when Umbriel leaves the window undecorated. Minimize appears only when the window can be minimized. You can [hide these buttons](../../organize.md#hide-the-window-buttons).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `button_background` | bool | `true` | Draw colored button backgrounds. `false` leaves only the symbols. |
| `button_corner_radius` | int | `-1` | Button corner radius, 0 to 100. `-1` follows the window's `corner_radius`. Large values make circles. |
| `button_gap` | int | `8` | Space between buttons, 0 to 100. |
| `button_glyph` | enum | `"hover"` | Show button symbols `always`, on `hover` or `never`. |
| `button_glyph_size` | int | `-1` | Symbol size in logical pixels, 1 to 128. `-1` is half the button. |
| `button_glyph_stroke` | float | `-1.0` | Symbol line width, 0.5 to 16. `-1` is a twelfth of the button. |
| `button_padding` | int | `-1` | Space between the buttons and the bar's edge, 0 to 100. `-1` matches the space above the buttons. |
| `button_position` | enum | `"right"` | `"left"` or `"right"`. |
| `button_size` | int | `-1` | Button size in logical pixels, 1 to `height`. `-1` derives it from `height`. |
| `buttons` | string array | `["minimize", "maximize", "close"]` | Buttons from the title outward. The last sits at the edge. Each may appear once. `[]` for none. |
| `font` | string | `"sans 10"` | Pango font description. |
| `height` | int | `28` | Bar height in logical pixels, 16 to 128. |
| `mode` | enum | `"off"` | A Pollen session without your own `umbriel/config.toml` uses `negotiated`. Choose `off`, `negotiated`, `on` or `forced`. Use `forced` to show a title bar even if the app asks to draw its own. |
| `title_align` | enum | `"left"` | `"left"`, `"center"`, or `"right"`. Centered titles move aside only as far as needed to clear the buttons. |

## `[appearance.title_bar.actions]`

Run an [action](actions.md) when you use the mouse on a title bar.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `double_click` | string | `"window-toggle-maximize"` | Action for a double click. |
| `middle_click` | string |  | Action for a middle click. |
| `right_click` | string |  | Action for a right click. |
| `scroll_down` | string |  | Action for scrolling down. |
| `scroll_up` | string |  | Action for scrolling up. |

## `[colors.title_bar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background` | color | `"#292933ff"` | Bar background of the focused and other windows. |
| `background_unfocused` | color | `"#1a1a1fff"` | Bar background of the focused and other windows. |
| `close` | color | `"#ff6b6bff"` | Button backgrounds. |
| `close_glyph` | color | `"#141419ff"` | Button symbols at rest. |
| `close_glyph_hover` | color | `"#141419ff"` | Button symbols while hovered or pressed. |
| `maximize` | color | `"#7aa3ffff"` | Button backgrounds. |
| `maximize_glyph` | color | `"#141419ff"` | Button symbols at rest. |
| `maximize_glyph_hover` | color | `"#141419ff"` | Button symbols while hovered or pressed. |
| `minimize` | color | `"#ffd166ff"` | Button backgrounds. |
| `minimize_glyph` | color | `"#141419ff"` | Button symbols at rest. |
| `minimize_glyph_hover` | color | `"#141419ff"` | Button symbols while hovered or pressed. |
| `text` | color | `"#e8e8eaff"` | Title text of the focused and other windows. |
| `text_unfocused` | color | `"#8a8a92ff"` | Title text of the focused and other windows. |

## `[appearance.tab_bar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `attach` | enum | `"none"` | `"none"` keeps the bar apart by `gap`. `"joined"` sets it against the window's border. `"framed"` draws one border around both. |
| `corner_radius` | int | `-1` | Slot corner radius. `-1` follows `corner_radius`. |
| `font` | string | `"sans 10"` | Title font as a Pango description, such as `"Inter Bold 9"`. |
| `gap` | int | `-1` | Space between the bar and its window, from 0 to 500. `-1` follows the layout `gap`. |
| `height` | int | `24` | Thickness of the tab bar in logical pixels, from `2` to `400`. On the left or right, this sets the width. |
| `hide_when_single` | bool | `false` | Draw no bar, and reserve no space, while a tab group holds one window. It stays a group, so the next window to join becomes a tab. |
| `max_tabs` | int | `0` | Slots the bar shows at once, from 0 to 64. `0` shows every tab. |
| `overflow` | enum | `"scroll"` | What a bar does with more tabs than `max_tabs`. `"scroll"` keeps the slots at their size and shows a run of tabs that follows the active one, with a `‹` and a `›` button at the ends that select the previous and next tab. `"shrink"` narrows the slots until every tab fits. |
| `padding` | int | `8` | Space a title keeps from either end of its slot. |
| `position` | enum | `"top"` | Place the tab bar at the `top`, `bottom`, `left` or `right` of the group. |
| `tab_gap` | int | `2` | Space between neighbouring slots. |
| `title_align` | enum | `"center"` | `"left"`, `"center"`, or `"right"` within the slot. |
| `title_format` | string | `"{title}"` | Slot label. `{title}`, `{app_id}`, and `{index}` (from 1) are replaced. A window without a title shows its app id. Set `""` to draw the slots without text, and pair it with a small `height` for a thin strip. |
| `visible` | bool | `true` | Draw bars. `false` hides the bar of every group that has not shown its own with `column-show-tab-bar` or `column-toggle-tab-bar`. The tabs take its space and keep working from the keyboard. Those actions hide or show one group's bar whatever this says. |

## `[colors.tab_bar]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `active` | color | `"#7aa3ffff"` | The active tab's slot in the focused column. |
| `active_text` | color | `"#141419ff"` | Its title. |
| `active_unfocused` | color | `"#292933ff"` | The active tab's slot in any other column. |
| `active_unfocused_text` | color | `"#e8e8eaff"` | Its title. |
| `background` | color | `"#1a1a1fff"` | Slots of tabs that are neither active nor urgent. |
| `tab_gap` | color | `"#0d0d10ff"` | Space between neighbouring slots. |
| `text` | color | `"#8a8a92ff"` | Their titles. |
| `urgent` | color | `"#ff6b6bff"` | The slot of a hidden tab that asks for attention. |
| `urgent_text` | color | `"#141419ff"` | Its title. |
