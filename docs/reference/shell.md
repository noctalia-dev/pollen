---
section: Pollen
config: pollen
order: 2
icon: book
label: Desktop and shortcuts
---

# Desktop, accessibility and shortcuts

These settings apply across the desktop. For a larger interface, start with [text size and motion](../reading.md).

## `[include]`

See [which file wins](README.md#which-file-wins) if a change seems to have no effect.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `autoload` | bool | `true` | Set to `false` in `config.toml` to load only explicitly included files from your folder. |
| `files` | string array | `[]` | Extra files or folders to load before the current file. |

## `[accessibility]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `font_scale` | float | `1.0` | Additional multiplier for text size. |
| `high_contrast` | bool | `false` | Pure black backgrounds and high-visibility borders. |
| `ui_scale` | float | `1.0` | Scale the controls and text in desktop panels and menus. |

## `[shell]`

For a 24-hour clock, use `%H:%M`. For a 12-hour clock, use `%I:%M %p`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `app_icon_color` | color |  | Shared color for components that tint application icons. |
| `app_icon_source` | enum | `"desktop"` | Choose icons from desktop entries or open windows. |
| `avatar_path` | string | `""` | Picture shown on the Home tab of Control Center. |
| `button_borders` | bool | `true` | Outline buttons as their style defines. |
| `card_borders` | bool | `true` | Outline section cards in Control Center tabs, launcher and clipboard previews, the setup wizard and Settings. |
| `circular_avatar` | bool | `true` | Keep the launcher and Control Center avatars circular. |
| `clipboard_auto_paste` | enum | `"auto"` | How to paste a selected entry. Choose `off`, `auto`, `ctrl_v`, `ctrl_shift_v` or `shift_insert`. |
| `clipboard_confirm_clear_history` | bool | `true` | Ask before Clear history and before deleting an unpinned entry. |
| `clipboard_enabled` | bool | `true` | Record copies in clipboard history. |
| `clipboard_history_max_entries` | int | `100` | Maximum unpinned entries (`10` to `10000`). |
| `clipboard_image_action_command` | string | `""` | Command for opening a copied image. |
| `clipboard_keep_from_closed_apps` | bool | `true` | Keep the last copy available after closing the source app. |
| `corner_radius_scale` | float | `1.0` | Corner rounding multiplier. Zero gives square corners. |
| `date_format` | string | `"%A, %x"` | Date format for the calendar, Home tab and lock screen. |
| `disable_mipmaps` | bool | `false` | Skip smaller image copies when scaling icons and wallpapers. |
| `external_ip_enabled` | bool | `false` | Look up your public IP address and show it in Control Center and the network widget tooltip. |
| `font_family` | string | `""` | Name of the font for desktop panels and controls. |
| `input_borders` | bool | `true` | Resting outline on text fields and select triggers. |
| `lang` | string | `""` | Language tag such as `pt-BR`. Leave empty to follow the system. |
| `launch_apps_as_systemd_services` | bool | `false` | Start applications in separate systemd user services. |
| `launch_apps_custom_command` | string | `""` | Command used to start applications. Use `$CMD` for the app command. |
| `offline_mode` | bool | `false` | Stop the desktop from making HTTP requests. |
| `panel_anchor_bar` | string | `""` | Bar to use for a panel opened away from any bar. |
| `password_style` | enum | `"default"` | Use `default` for dots or `random` for changing shapes as you type. |
| `polkit_colorize_icons` | bool | `false` | Tint app icons in authentication prompts. |
| `popup_borders` | bool | `true` | Outline context menus, select dropdowns and tray or dock menus. |
| `popup_shadows` | bool | `true` | Cast the global `[shell.shadow]` behind popups and dropdowns. |
| `readline_shortcuts` | bool | `false` | Use Readline editing shortcuts in text fields. |
| `screen_time_colorize_icons` | bool | `false` | Tint application icons in Screen Time. |
| `screen_time_enabled` | bool | `false` | Track per-app usage for the Control Center screen-time view and its shortcut. |
| `settings_expand_all_groups` | bool | `false` | Expand all settings groups on opening a page. Otherwise only the first opens. |
| `settings_show_advanced` | bool | `true` | Open Settings with advanced entries visible. |
| `settings_window_translucent` | bool | `false` | Draw the Settings window background translucent. |
| `setup_wizard_enabled` | bool | `true` | When `false`, the setup wizard never opens on startup, even if `.setup-complete` is missing. |
| `shared_gl_context` | bool | `true` | Share graphics resources between surfaces. |
| `show_close_buttons` | bool | `true` | Show close buttons on panels, toasts, popups, dialogs, sheets and the Settings window. |
| `show_location` | bool | `true` | When `false`, hide the weather location and coordinates on the desktop. |
| `telemetry_enabled` | bool | `false` | Send an anonymous usage report at startup. |
| `time_format` | string | `"{:%H:%M}"` | Time format for the calendar, Home tab and lock screen. |
| `umbriel_overview_type_to_launch_enabled` | bool | `false` | On Umbriel, type a letter or number in the overview to start a launcher search. |

## `[shell.animation]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | `false` disables all animated transitions. |
| `speed` | float | `1.0` | Animation speed multiplier. Use `0.5` for half speed or `2` for double speed. |

## `[shell.keyboard_layout.custom_labels]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `<layout>` | string |  | Short label to show for a full keyboard layout name. |

## `[shell.mpris]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `blacklist` | string array | `[]` | Players to exclude from media controls. |

## `[shell.privacy]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cam_filter_regex` | string | `""` | Ignore camera clients whose process name matches. |
| `mic_filter_regex` | string | `""` | Ignore microphone clients whose app name matches. |
| `screen_filter_regex` | string | `""` | Ignore screen-share clients whose app name matches. |

## `[shell.screen_corners]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Overlay black rounded corners on each screen. |
| `size` | int | `32` | Corner radius in logical pixels (`1` to `100`). |

## `[shell.shadow]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `alpha` | float | `0.55` | Shadow opacity, multiplied by each component's background opacity. |
| `direction` | enum | `"down"` | `center`, `up`, `down`, `left`, `right`, `up_left`, `up_right`, `down_left` or `down_right`. |

## `[storage]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `key_file` | string | `""` | Absolute path to a regular file with exactly 64 lowercase hex characters (32 random bytes), optional final LF. |
| `key_source` | enum | `"secret-service"` | Choose where to keep the key used to encrypt saved history. |

## `[keybinds]`

These shortcuts work inside panels. Umbriel handles [global shortcuts and hot corners](shortcuts.md).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cancel` | string array | `["Escape"]` | Close the current panel or cancel an action. |
| `category_next` | string array | `["Ctrl+Tab"]` | Move to the next launcher category or Control Center tab. |
| `category_previous` | string array | `["Ctrl+Shift+ISO_Left_Tab"]` | Move to the previous launcher category or Control Center tab. |
| `copy` | string array | `["Ctrl+c"]` | Copy the selected region or item (for example, force a screenshot region to copy). |
| `delete` | string array | `["Delete"]` | Delete the selected item after confirmation (for example, a clipboard history entry). |
| `down` | string array | `["Down"]` | Move down in the current selection. |
| `left` | string array | `["Left"]` | Move left in the current selection. |
| `right` | string array | `["Right"]` | Move right in the current selection. |
| `save` | string array | `["Ctrl+s"]` | Save the selected region or item to a file. |
| `select_all` | string array | `["Ctrl+a"]` | Select the whole desktop (every monitor) during region screenshot capture. |
| `tab_next` | string array | `["Tab"]` | Move to the next pane. |
| `tab_previous` | string array | `["Shift+ISO_Left_Tab"]` | Move to the previous pane. |
| `up` | string array | `["Up"]` | Move up in the current selection. |
| `validate` | string array | `["Return", "KP_Enter", "space"]` | Activate the selected item or confirm a choice. |
