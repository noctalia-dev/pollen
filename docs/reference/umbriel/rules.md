---
section: Umbriel
config: umbriel
order: 10
icon: layers
---

# Window and layer rules

Window rules control app windows. Layer rules control surfaces such as bars, launchers and notifications. To set them up in Settings, see [Window rules](../../window-rules.md).

## `[[window_rule]]`

A window must meet every `match` key in a rule. A rule without any applies to all windows. Names and titles are regular expressions, and a list matches any of its values.

```toml
[[window_rule]]
match.app_id = "^firefox$"
default_workspace = 2
```

Rules apply in order. When two matches change the same setting, the later rule wins. Placement keys starting with `default_` apply when the window opens. See [workspaces](workspaces.md) to create a named destination.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `allow_shortcuts_inhibit` | bool |  | Let the app take over compositor shortcuts. |
| `attach_to_parent` | bool |  | Attach dialogs and Xwayland tools to a parent window. |
| `backdrop_effect` | string |  | Select a `backdrop` preset behind the client area, translucent Umbriel title bar, and descendant XDG popups, or `"off"` to restore native blur settings. Works with `blur` and `blur_popups` disabled. |
| `background_render` | bool |  | Keep drawing while hidden. |
| `block_capture` | bool |  | Leave the window out of screenshots and recordings. |
| `block_move` | bool |  | Ignore pointer drags that would move the window. |
| `blur` | bool |  | Blur behind the window, including a translucent Umbriel title bar. |
| `blur_client_requests` | bool |  | Honor client blur requests for the window and its popups. Overrides `appearance.blur.client_requests`. |
| `blur_ignore_alpha` | float |  | Skip blur where the content is more transparent than this, 0.0 to 1.0. |
| `blur_optimized` | bool |  | Override `appearance.blur.optimized`. |
| `blur_popups` | bool |  | Also blur the window's popups. Popups always blur the live content behind them. |
| `border_color_focused` | color |  | Override `colors.border.focused`. |
| `border_color_outer` | color |  | Override `colors.border.outer`. |
| `border_color_unfocused` | color |  | Override `colors.border.unfocused`. |
| `border_effect` | string |  | Replace `effects.border` with a border preset or pool, or `"off"`. |
| `border_effect_unfocused` | bool |  | Override `effects.border_unfocused` with `true` or `false`. |
| `border_width` | int |  | Override `appearance.border_width`, 0 to 100. |
| `confine_pointer` | bool |  | Keep the pointer inside the window while it has keyboard focus. |
| `corner_radius` | int |  | Override `appearance.corner_radius`, 0 to 100. |
| `default_column_display` | enum |  | Show the column the window opens in stacked (`normal`) or as tabs (`tabbed`). |
| `default_floating` | bool |  | Force floating or tiling. |
| `default_floating_size` | table |  | Floating size as a fraction of the usable area, such as `{ width = 0.5, height = 0.6 }`. Each side accepts 0.1 to 1. |
| `default_floating_size_px` | table |  | Floating size in pixels, such as `{ width = 900, height = 600 }`. |
| `default_focused` | bool |  | Override whether the new window takes focus. |
| `default_fullscreen` | bool |  | Open fullscreen. |
| `default_maximize` | bool |  | Open maximized within the layout's gaps. |
| `default_maximize_to_edges` | bool |  | Open maximized without gaps, struts, or borders. |
| `default_output` | string |  | Open on this output. |
| `default_pinned` | bool |  | Open pinned above normal windows. |
| `default_position` | table |  | Floating position, such as `{ anchor = "top_right", x = 20, y = 20 }`. Set both `x` and `y`. Anchors are `center` (the default), `top`, `bottom`, `left`, `right` and the four corners, such as `top_left`. |
| `default_scratchpad` | string |  | Store in a scratchpad. |
| `default_scrolling_column` | string |  | Join matching windows into one named scrolling column. |
| `default_scrolling_column_order` | int |  | Order inside a named scrolling column. |
| `default_scrolling_extent` | float |  | Initial scrolling column width as a fraction of the viewport. |
| `default_scrolling_extent_px` | int |  | Initial scrolling column width in pixels. |
| `default_workspace` | int or string |  | Open on a workspace by number (1 to 64) or name. |
| `dim_behind` | float |  | Darken what is below the window on its output, 0.0 to 1.0. |
| `focus_on_activate` | bool |  | Override `general.focus_on_activate`. |
| `hdr` | enum |  | Override the output's HDR policy with `off`, `on`, `auto` or `fullscreen`. |
| `inherit_scratchpad` | bool |  | Open in the same scratchpad as the focused window of the same app. Rules that set an output, workspace, scratchpad or `default_pinned` take priority. |
| `match.app_id` | string or string array |  | The application ID. |
| `match.at_startup` | bool |  | Whether the session is within its first 60 seconds. |
| `match.content_type` | enum |  | `"none"`, `"photo"`, `"video"`, or `"game"`. |
| `match.initial_title` | string or string array |  | The title the window opened with. |
| `match.is_alone` | bool |  | Alone in its workspace's tiled layout. |
| `match.is_cast_target` | bool |  | Captured by a window share or window screenshot. |
| `match.is_dialog` | bool |  | Whether the application named a parent window for it. |
| `match.is_floating` | bool |  | Floating. |
| `match.is_focused` | bool |  | Focus. |
| `match.is_fullscreen` | bool |  | Fullscreen. |
| `match.is_maximized` | bool |  | Maximized, including maximized to the edges. |
| `match.is_maximized_to_edges` | bool |  | Maximized to the edges. |
| `match.is_only_window` | bool |  | The only window on its workspace, floating ones included. |
| `match.is_pinned` | bool |  | Pinned. |
| `match.is_scratchpad` | bool |  | In a scratchpad. |
| `match.layout` | enum or array |  | Match windows in the `stacking`, `scrolling`, `dwindle` or `master` layout. |
| `match.output` | string or string array |  | The output the window is on, or for an opening window, the output its placement rules select. |
| `match.sandbox_engine` | string or string array |  | The sandbox the app runs in, such as `^org[.]flatpak$`. Apps cannot change it. |
| `match.title` | string or string array |  | The window title. |
| `match.workspace` | int or string |  | Exact workspace name or position from 1 to 64 on its display. |
| `match.xdg_tag` | string or string array |  | A tag the application sets on its window. |
| `opacity` | float |  | Surface opacity, 0.0 to 1.0. |
| `outer_border_width` | int |  | Override `appearance.outer_border_width`, 0 to 100. |
| `shadow` | bool |  | Override `appearance.shadow.enabled`. |
| `tearing` | bool |  | Request (`true`) or veto (`false`) tearing. |
| `title_bar` | enum |  | `"on"`, `"negotiated"`, `"forced"`, or `"off"`. Overrides `appearance.title_bar.mode`. |
| `title_bar_background` | color |  | Override `colors.title_bar.background`. |
| `title_bar_background_unfocused` | color |  | Override `colors.title_bar.background_unfocused`. |
| `title_bar_button_background` | bool |  | Override `appearance.title_bar.button_background`. |
| `title_bar_button_corner_radius` | int |  | Override `appearance.title_bar.button_corner_radius`, -1 to 100. |
| `title_bar_button_gap` | int |  | Override `appearance.title_bar.button_gap`, 0 to 100. |
| `title_bar_button_glyph` | enum |  | Override `appearance.title_bar.button_glyph` (`"always"`, `"hover"`, `"never"`). |
| `title_bar_button_glyph_size` | int |  | Override `appearance.title_bar.button_glyph_size`, -1 to 128. |
| `title_bar_button_glyph_stroke` | float |  | Override `appearance.title_bar.button_glyph_stroke`, -1.0 to 16.0. |
| `title_bar_button_padding` | int |  | Override `appearance.title_bar.button_padding`, -1 to 100. |
| `title_bar_button_position` | enum |  | Override `appearance.title_bar.button_position` (`"left"`, `"right"`). |
| `title_bar_button_size` | int |  | Override `appearance.title_bar.button_size`, -1 to 128. |
| `title_bar_buttons` | string array |  | Choose `minimize`, `maximize` and `close` in the order you want, starting next to the title. |
| `title_bar_close` | color |  | Override `colors.title_bar.close`. |
| `title_bar_close_glyph` | color |  | Override `colors.title_bar.close_glyph`. |
| `title_bar_close_glyph_hover` | color |  | Override `colors.title_bar.close_glyph_hover`. |
| `title_bar_font` | string |  | Override `appearance.title_bar.font`. |
| `title_bar_height` | int |  | Override `appearance.title_bar.height`, 16 to 128. |
| `title_bar_maximize` | color |  | Override `colors.title_bar.maximize`. |
| `title_bar_maximize_glyph` | color |  | Override `colors.title_bar.maximize_glyph`. |
| `title_bar_maximize_glyph_hover` | color |  | Override `colors.title_bar.maximize_glyph_hover`. |
| `title_bar_minimize` | color |  | Override `colors.title_bar.minimize`. |
| `title_bar_minimize_glyph` | color |  | Override `colors.title_bar.minimize_glyph`. |
| `title_bar_minimize_glyph_hover` | color |  | Override `colors.title_bar.minimize_glyph_hover`. |
| `title_bar_text` | color |  | Override `colors.title_bar.text`. |
| `title_bar_text_unfocused` | color |  | Override `colors.title_bar.text_unfocused`. |
| `title_bar_title_align` | enum |  | Override `appearance.title_bar.title_align` (`"left"`, `"center"`, `"right"`). |
| `touchpad_scroll_factor` | float |  | Touchpad scroll speed multiplier, 0.1 to 10.0. |
| `vrr` | enum |  | Override the display’s refresh rate policy with `disabled`, `always` or `fullscreen`. |
| `window_effect` | string |  | Replace `effects.window` with a window preset or pool, or `"off"`. |
| `windowed_fullscreen` | bool |  | Keep client-requested fullscreen inside the window. |

A rule can also change the window’s own [animations](animation.md#events). Use `animation.` followed by `windows_in`, `windows_out`, `windows_move`, `windows_resize`, `windows_opacity`, `border` or `dim_unfocused`, then the event’s key.

```toml
[[window_rule]]
match.is_floating = true
animation.windows_in.style = "fade"
animation.windows_in.curve = "ease_out"
animation.windows_in.duration_ms = 150
```

## `[[layer_rule]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `backdrop_effect` | string |  | Draw a `backdrop` preset behind the surface. |
| `block_capture` | bool |  | Leave the surface out of screenshots and recordings. |
| `blur` | bool |  | Enable/disable blur for the layer surface. |
| `blur_ignore_alpha` | float |  | Skip blur below an alpha threshold. |
| `blur_optimized` | bool |  | Override the global optimized-blur choice. Pollen surfaces drawn as one shape share one choice: a panel attached to a bar follows the bar, and anything joined to the screen frame follows the frame. |
| `blur_popups` | bool |  | Enable/disable blur for descendant XDG popups. |
| `corner_radius` | int |  | Corner radius for blur and backdrop effects, 0 to 1000. Used only when the surface does not request its own blur region. |
| `dim_behind` | float |  | Darken content below this layer on its output. `0.0`–`1.0`, default `0.0`. |
| `match.at_startup` | bool |  | Match during or after the first 60 seconds. |
| `match.layer` | enum |  | Match `"background"`, `"bottom"`, `"top"`, or `"overlay"`. |
| `match.namespace` | string or string array |  | Match the layer surface namespace. |

## `[[security_context_rule]]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `allow_globals` | string array | `[]` | Wayland interfaces available to matching sandboxed clients. |
| `match.app_id` | string or string array |  | Exact regular-expression match against the application ID. |
| `match.sandbox_engine` | string or string array |  | Exact regular-expression match against the sandbox engine. |
