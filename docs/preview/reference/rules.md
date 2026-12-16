---
section: Umbriel reference
config: umbriel
order: 10
icon: layers
label: Window and panel rules
---

# Window and panel rules

Use a rule to match certain windows or panels. For example, a window rule can send one app to the workspace where you normally use it.

## `[[window_rule]]`

Each entry matches one set of windows. Placement keys starting with `default_` apply when the window opens. See [workspaces](workspaces.md) to create a named destination.

| Key | What it controls |
| --- | --- |
| `allow_shortcuts_inhibit` | Let the app take over compositor shortcuts. |
| `attach_to_parent` | Attach dialogs and Xwayland tools to a parent window. |
| `backdrop_effect` | Select a `backdrop` preset behind the client area, translucent Umbriel title bar, and descendant XDG popups, or `"off"` to restore native blur settings. Works with `blur` and `blur_popups` disabled. |
| `background_render` | Keep drawing while hidden. |
| `block_capture` | Leave the window out of screenshots and recordings. |
| `blur` | Blur behind the window, including a translucent Umbriel title bar. |
| `blur_client_requests` | Honor client blur requests for the window and its popups. Overrides `appearance.blur.client_requests`. |
| `blur_ignore_alpha` | Skip blur where the content is more transparent than this, 0.0 to 1.0. |
| `blur_optimized` | Override `appearance.blur.optimized`. |
| `blur_popups` | Also blur the window's popups. Popups always blur the live content behind them. |
| `border_color_focused` | Override `colors.border.focused`. |
| `border_color_outer` | Override `colors.border.outer`. |
| `border_color_unfocused` | Override `colors.border.unfocused`. |
| `border_effect` | Replace `effects.border` with a border preset or pool, or `"off"`. |
| `border_effect_unfocused` | Override `effects.border_unfocused` with `true` or `false`. |
| `border_width` | Override `appearance.border_width`, 0 to 100. |
| `confine_pointer` | Keep the pointer inside the window while it has keyboard focus. |
| `corner_radius` | Override `appearance.corner_radius`, 0 to 100. |
| `default_column_display` | Show the column the window opens in stacked or as tabs. |
| `default_floating` | Force floating or tiling. |
| `default_floating_size` | Floating size as a fraction of the usable area. |
| `default_floating_size_px` | Floating size in pixels. |
| `default_focused` | Override whether the new window takes focus. |
| `default_fullscreen` | Open fullscreen. |
| `default_maximize` | Open maximized within the layout's gaps. |
| `default_maximize_to_edges` | Open maximized without gaps, struts, or borders. |
| `default_output` | Open on this output. |
| `default_pinned` | Open pinned above normal windows. |
| `default_position` | Floating position from a named anchor. |
| `default_scratchpad` | Store in a scratchpad. |
| `default_scrolling_column` | Join matching windows into one named scrolling column. |
| `default_scrolling_column_order` | Order inside a named scrolling column. |
| `default_scrolling_extent` | Initial scrolling column width as a fraction of the viewport. |
| `default_scrolling_extent_px` | Initial scrolling column width in pixels. |
| `default_workspace` | Open on this workspace. |
| `dim_behind` | Darken what is below the window on its output, 0.0 to 1.0. |
| `focus_on_activate` | Override `general.focus_on_activate`. |
| `hdr` | Override the output's HDR policy. |
| `match.app_id` | The application ID. |
| `match.at_startup` | Whether the session is within its first 60 seconds. |
| `match.content_type` | `"none"`, `"photo"`, `"video"`, or `"game"`. |
| `match.is_alone` | Alone in its workspace's tiled layout. |
| `match.is_cast_target` | Captured by a window share or window screenshot. |
| `match.is_dialog` | Whether the application named a parent window for it. |
| `match.is_floating` | Floating. |
| `match.is_focused` | Focus. |
| `match.is_fullscreen` | Fullscreen. |
| `match.is_maximized` | Maximized, including maximized to the edges. |
| `match.is_maximized_to_edges` | Maximized to the edges. |
| `match.is_only_window` | The only window on its workspace, floating ones included. |
| `match.is_pinned` | Pinned. |
| `match.is_scratchpad` | In a scratchpad. |
| `match.layout` | Match windows in the `stacking`, `scrolling`, `dwindle` or `master` layout. |
| `match.output` | The output the window is on, or for an opening window, the output its placement rules select. |
| `match.title` | The window title. |
| `match.xdg_tag` | A tag the application sets on its window. |
| `opacity` | Surface opacity, 0.0 to 1.0. |
| `outer_border_width` | Override `appearance.outer_border_width`, 0 to 100. |
| `shadow` | Override `appearance.shadow.enabled`. |
| `tearing` | Request (`true`) or veto (`false`) tearing. |
| `title_bar` | `"on"`, `"negotiated"`, `"forced"`, or `"off"`. Overrides `appearance.title_bar.mode`. |
| `title_bar_background` | Override `colors.title_bar.background`. |
| `title_bar_background_unfocused` | Override `colors.title_bar.background_unfocused`. |
| `title_bar_button_background` | Override `appearance.title_bar.button_background`. |
| `title_bar_button_corner_radius` | Override `appearance.title_bar.button_corner_radius`, -1 to 100. |
| `title_bar_button_gap` | Override `appearance.title_bar.button_gap`, 0 to 100. |
| `title_bar_button_glyph` | Override `appearance.title_bar.button_glyph` (`"always"`, `"hover"`, `"never"`). |
| `title_bar_button_glyph_size` | Override `appearance.title_bar.button_glyph_size`, -1 to 128. |
| `title_bar_button_glyph_stroke` | Override `appearance.title_bar.button_glyph_stroke`, -1.0 to 16.0. |
| `title_bar_button_padding` | Override `appearance.title_bar.button_padding`, -1 to 100. |
| `title_bar_button_position` | Override `appearance.title_bar.button_position` (`"left"`, `"right"`). |
| `title_bar_button_size` | Override `appearance.title_bar.button_size`, -1 to 128. |
| `title_bar_buttons` | Choose `minimize`, `maximize` and `close` in the order you want, starting next to the title. |
| `title_bar_close` | Override `colors.title_bar.close`. |
| `title_bar_close_glyph` | Override `colors.title_bar.close_glyph`. |
| `title_bar_close_glyph_hover` | Override `colors.title_bar.close_glyph_hover`. |
| `title_bar_font` | Override `appearance.title_bar.font`. |
| `title_bar_height` | Override `appearance.title_bar.height`, 16 to 128. |
| `title_bar_maximize` | Override `colors.title_bar.maximize`. |
| `title_bar_maximize_glyph` | Override `colors.title_bar.maximize_glyph`. |
| `title_bar_maximize_glyph_hover` | Override `colors.title_bar.maximize_glyph_hover`. |
| `title_bar_minimize` | Override `colors.title_bar.minimize`. |
| `title_bar_minimize_glyph` | Override `colors.title_bar.minimize_glyph`. |
| `title_bar_minimize_glyph_hover` | Override `colors.title_bar.minimize_glyph_hover`. |
| `title_bar_text` | Override `colors.title_bar.text`. |
| `title_bar_text_unfocused` | Override `colors.title_bar.text_unfocused`. |
| `title_bar_title_align` | Override `appearance.title_bar.title_align` (`"left"`, `"center"`, `"right"`). |
| `touchpad_scroll_factor` | Touchpad scroll speed multiplier, 0.1 to 10.0. |
| `vrr` | Override the display’s refresh rate policy with `disabled`, `always` or `fullscreen`. |
| `window_effect` | Replace `effects.window` with a window preset or pool, or `"off"`. |
| `windowed_fullscreen` | Keep client-requested fullscreen inside the window. |

## `[[layer_rule]]`

These rules apply to surfaces such as panels and overlays.

| Key | What it controls |
| --- | --- |
| `block_capture` | Leave the surface out of screenshots and recordings. |
| `blur` | Enable/disable blur for the layer surface. |
| `blur_ignore_alpha` | Skip blur below an alpha threshold. |
| `blur_optimized` | Override the global optimized-blur choice. |
| `blur_popups` | Enable/disable blur for descendant XDG popups. |
| `dim_behind` | Darken content below this layer on its output. `0.0`–`1.0`, default `0.0`. |
| `match.at_startup` | Match during or after the first 60 seconds. |
| `match.layer` | Match `"background"`, `"bottom"`, `"top"`, or `"overlay"`. |
| `match.namespace` | Match the layer surface namespace. |

## `[[security_context_rule]]`

| Key | What it controls |
| --- | --- |
| `allow_globals` | Wayland interfaces available to matching sandboxed clients. |
| `match.app_id` | Exact regular-expression match against the application ID. |
| `match.sandbox_engine` | Exact regular-expression match against the sandbox engine. |
