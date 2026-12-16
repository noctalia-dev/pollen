---
section: Reference
order: 2
icon: book
label: Shell and shortcuts
---

# Shell, accessibility and shortcuts

Look up desktop-wide settings for Noctalia. For a larger interface, start with [text size and motion](../reading.md).

## `[include]`

Noctalia reads your files from `~/.config/noctalia/`. See [file order and overrides](README.md#which-file-wins).

| Key | What it controls |
| --- | --- |
| `autoload` | Set to `false` in `config.toml` to load only explicitly included files from your folder. |
| `files` | Extra files or folders to load before the current file. |

## `[accessibility]`

| Key | What it controls |
| --- | --- |
| `font_scale` | Additional multiplier for text size. |
| `high_contrast` | Pure black backgrounds and high-visibility borders. |
| `ui_scale` | Scale the controls and text in desktop panels and menus. |

## `[shell]`

For date and time placeholders see [format tokens](https://docs.noctalia.dev/noctalia/configuration/date-format-tokens/).

| Key | What it controls |
| --- | --- |
| `app_icon_color` | Shared color for components that tint application icons. |
| `app_icon_source` | Choose icons from desktop entries or open windows. |
| `avatar_path` | Avatar shown in shell UI such as the Control Center Home tab. |
| `button_borders` | Outline buttons as their style defines. |
| `card_borders` | Outline section cards in Control Center tabs, launcher and clipboard previews, the setup wizard and Settings. |
| `circular_avatar` | Keep the launcher and Control Center avatars circular. |
| `clipboard_auto_paste` | How to paste a selected entry. Choose `off`, `auto`, `ctrl_v`, `ctrl_shift_v` or `shift_insert`. |
| `clipboard_confirm_clear_history` | Ask before Clear history and before deleting an unpinned entry. |
| `clipboard_enabled` | Record copies in clipboard history. |
| `clipboard_history_max_entries` | Maximum unpinned entries (`10` to `10000`). |
| `clipboard_image_action_command` | Command for opening a copied image. |
| `clipboard_keep_from_closed_apps` | Keep the last copy available after closing the source app. |
| `corner_radius_scale` | Corner rounding multiplier. Zero gives square corners. |
| `date_format` | Date format for the calendar, Home tab and lock screen. |
| `disable_mipmaps` | Skip smaller image copies when scaling icons and wallpapers. |
| `external_ip_enabled` | Resolve your public WAN IP via `api.noctalia.dev/ip` and show it in the Control Center network tab and network widget tooltip. |
| `font_family` | Name of the font for desktop panels and controls. |
| `input_borders` | Resting outline on text fields and select triggers. |
| `lang` | Language tag such as `pt-BR`. Leave empty to follow the system. |
| `launch_apps_as_systemd_services` | Start applications in separate systemd user services. |
| `launch_apps_custom_command` | Command used to start applications. Noctalia replaces `$CMD` with the app command. |
| `niri_overview_type_to_launch_enabled` | On niri, typing a letter or number in the overview opens the launcher with that query. |
| `offline_mode` | Block Noctalia’s outgoing HTTP requests. |
| `panel_anchor_bar` | Bar to use for a panel opened away from any bar. |
| `password_style` | Use `default` for dots or `random` for changing shapes as you type. |
| `polkit_agent` | Register Noctalia's native polkit agent on `org.freedesktop.PolicyKit1`. |
| `polkit_colorize_icons` | Tint app icons in authentication prompts. |
| `popup_borders` | Outline context menus, select dropdowns and tray or dock menus. |
| `popup_shadows` | Cast the global `[shell.shadow]` behind popups and dropdowns. |
| `readline_shortcuts` | Use Readline editing shortcuts in text fields. |
| `screen_time_colorize_icons` | Tint application icons in Screen Time. |
| `screen_time_enabled` | Track per-app usage for the Control Center screen-time view and its shortcut. |
| `settings_expand_all_groups` | Expand all settings groups on opening a page. Otherwise only the first opens. |
| `settings_show_advanced` | Open Settings with advanced entries visible. |
| `settings_window_translucent` | Draw the Settings window background translucent. |
| `setup_wizard_enabled` | When `false`, the setup wizard never opens on startup, even if `.setup-complete` is missing. |
| `shared_gl_context` | Share graphics resources between surfaces. |
| `show_close_buttons` | Show close buttons on panels, toasts, popups, dialogs, sheets and the Settings window. |
| `show_location` | When `false`, weather location text and coordinates are hidden in shell surfaces. |
| `telemetry_enabled` | Send an anonymous usage report at startup. |
| `time_format` | Time format for the calendar, Home tab and lock screen. |
| `umbriel_overview_type_to_launch_enabled` | On Umbriel, type a letter or number in the overview to start a launcher search. |

## `[shell.animation]`

| Key | What it controls |
| --- | --- |
| `enabled` | `false` disables all animated transitions. |
| `speed` | Animation speed multiplier. Use `0.5` for half speed or `2` for double speed. |

## `[shell.keyboard_layout.custom_labels]`

| Key | What it controls |
| --- | --- |
| `<layout>` | Short label to show for a full keyboard layout name. |

## `[shell.mpris]`

| Key | What it controls |
| --- | --- |
| `blacklist` | Players to exclude from media controls. |

## `[shell.privacy]`

| Key | What it controls |
| --- | --- |
| `cam_filter_regex` | Ignore camera clients whose process name matches. |
| `mic_filter_regex` | Ignore microphone clients whose app name matches. |
| `screen_filter_regex` | Ignore screen-share clients whose app name matches. |

## `[shell.screen_corners]`

| Key | What it controls |
| --- | --- |
| `enabled` | Overlay black rounded corners on each screen. |
| `size` | Corner radius in logical pixels (`1` to `100`). |

## `[shell.shadow]`

| Key | What it controls |
| --- | --- |
| `alpha` | Shadow opacity, multiplied by each component's background opacity. |
| `direction` | `center`, `up`, `down`, `left`, `right`, `up_left`, `up_right`, `down_left` or `down_right`. |

## `[storage]`

| Key | What it controls |
| --- | --- |
| `key_file` | Absolute path to a regular file with exactly 64 lowercase hex characters (32 random bytes), optional final LF. |
| `key_source` | Choose where to keep the key used to encrypt saved history. |

## `[keybinds]`

These shortcuts work inside Noctalia. For global shortcuts, see [Umbriel keyboard shortcuts](../../umbriel/keybinds.md).

| Key | What it controls |
| --- | --- |
| `cancel` | Close the current panel or cancel an action. |
| `category_next` | Move to the next launcher category or Control Center tab. |
| `category_previous` | Move to the previous launcher category or Control Center tab. |
| `copy` | Copy the selected region or item (for example, force a screenshot region to copy). |
| `delete` | Delete the selected item after confirmation (for example, a clipboard history entry). |
| `down` | Move down in the current selection. |
| `left` | Move left in the current selection. |
| `right` | Move right in the current selection. |
| `save` | Save the selected region or item to a file. |
| `select_all` | Select the whole desktop (every monitor) during region screenshot capture. |
| `tab_next` | Move to the next pane. |
| `tab_previous` | Move to the previous pane. |
| `up` | Move up in the current selection. |
| `validate` | Activate the selected item or confirm a choice. |

## `[hot_corners]`

| Key | What it controls |
| --- | --- |
| `delay_ms` | How long the pointer must stay before the action runs. |
| `enabled` | Place invisible hit areas in the screen corners. |

## `[hot_corners.<corner>]`

Replace `<corner>` with `top_left`, `top_right`, `bottom_left` or `bottom_right`.

| Key | What it controls |
| --- | --- |
| `action` | Action when the pointer stays in this corner. |
| `command` | Shell command run when `action = "command"`. |
