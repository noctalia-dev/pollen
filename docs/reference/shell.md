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
| `high_contrast` | bool | `false` | Pure black backgrounds and high-visibility borders. |
| `ui_scale` | float | `1.0` | Scale the controls and text in desktop panels and menus. |

## `[shell]`

For a 24-hour clock, use `%H:%M`. For a 12-hour clock, use `%I:%M %p`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `app_icon_color` | color |  | Shared color for components that tint application icons. |
| `app_icon_source` | enum | `"desktop"` | Prefer the installed application icon (`"desktop"`) or the icon supplied by an individual window (`"window"`). If the preferred icon is missing, Desktop tries the other source. Grouped windows and app launchers use the application icon. |
| `avatar_path` | string | `""` | Overrides the account picture on the desktop. Choosing a new account picture in Settings clears this override after the picture is saved. |
| `button_borders` | bool | `true` | Outline buttons as their style defines. |
| `card_borders` | bool | `true` | Outline section cards in desktop panels. |
| `clipboard_auto_paste` | enum | `"auto"` | How to paste a selected entry. Choose `off`, `auto`, `ctrl_v`, `ctrl_shift_v` or `shift_insert`. |
| `clipboard_confirm_clear_history` | bool | `true` | Ask before Clear history and before deleting an unpinned entry. |
| `clipboard_enabled` | bool | `true` | Record copies in clipboard history. |
| `clipboard_history_max_entries` | int | `100` | Maximum unpinned entries (`10` to `10000`). |
| `clipboard_image_action_command` | string | `""` | Command run by **Open image** in the clipboard panel. `{path}` is replaced with the image file. Without it, the image is sent to standard input. Empty opens the default image app. |
| `clipboard_keep_from_closed_apps` | bool | `true` | Keep the last copy available after closing the source app. |
| `corner_radius_scale` | float | `1.0` | Scales interface corners from square (0) to twice their base radius (2). Includes bars and media covers. Profile pictures stay circular. |
| `date_format` | string | `"%A, %x"` | Date format for the calendar, Home tab and lock screen. |
| `disable_mipmaps` | bool | `false` | Skip smaller image copies when scaling icons and wallpapers. |
| `external_ip_enabled` | bool | `false` | Look up your public IP address and show it in Control Center and the network widget tooltip. |
| `icon_theme` | string | `""` | Icon theme directory name, such as `Papirus`, for the desktop and the window switcher. Choose or preview a theme in **Settings → Look & Feel → Appearance**. Leave empty to use the first installed theme from GSettings (`org.gnome.desktop.interface icon-theme`), GTK 3 or GTK 4 (`gtk-icon-theme-name` in `settings.ini`), in that order. Missing icons come from inherited themes, then `hicolor` and `Adwaita`. |
| `input_borders` | bool | `true` | Resting outline on text fields and select triggers. |
| `lang` | string | `""` | Language tag such as `pt-BR`. Leave empty to follow the system. |
| `launch_apps_as_systemd_services` | bool | `false` | Launch desktop entries as systemd user services. By default, the systemd session uses separate scopes for apps. |
| `launch_apps_custom_command` | string | `""` | Command used to start applications. Use `$CMD` for the app command. |
| `offline_mode` | bool | `false` | Stop the desktop from making HTTP requests. |
| `panel_anchor_bar` | string | `""` | Bar that panels follow when their position is `auto`, even when opened from another bar. Leave empty to follow the opening widget. |
| `password_style` | enum | `"default"` | Use `default` for dots or `random` for changing shapes as you type. |
| `popup_borders` | bool | `true` | Outline context menus, select dropdowns and bar widget menus. |
| `popup_shadows` | bool | `true` | Use the window shadow behind popups, dropdowns and tooltips. |
| `readline_shortcuts` | bool | `false` | Use Readline editing shortcuts in text fields. |
| `settings_always_expanded` | bool | `false` | Keep every section in Settings open instead of using **Show more**. |
| `settings_window_controls` | bool | `true` | Show window buttons in Settings. Turn off to hide them and ask the compositor to omit its title bar. |
| `shared_gl_context` | bool | `true` | Share graphics resources between surfaces. |
| `show_location` | bool | `true` | When `false`, hide the weather location and coordinates on the desktop. |
| `time_format` | string | `"%H:%M"` | Time format for the calendar, Home tab and lock screen. |
| `umbriel_audio_provider_enabled` | bool | `false` | Share the audio spectrum with Umbriel effects, even without a visualizer widget. |
| `umbriel_overview_type_to_launch_enabled` | bool | `true` | Start a launcher search by typing a letter or number in the workspace overview or Spread. Keybinds and window badges take priority. |

Choosing an icon theme in **Appearance** also sets the account preference for compatible apps on other desktops. **System default** restores the previous preference unless another app has changed it. The picker shows each theme name once. If several folders share a name, Pollen keeps the selected folder or uses the one set for your account.

## `[shell.animation]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `true` | `false` disables all animated transitions. |
| `speed` | float | `1.0` | Animation speed multiplier, 0.1 to 2.0. Use `0.5` for half speed or `2` for double speed. |

## `[shell.font]`

In **Settings → Look & Feel → Appearance**, select the interface or monospace font to search installed families and preview them. **Text size** sets the base size for both. Bar and widget overrides stay local.

With no family selected, Pollen uses the account's explicit `font-name` and `monospace-font-name` preferences in `org.gnome.desktop.interface`. For the interface font it also checks `gtk-font-name` in GTK 3 and then GTK 4 `settings.ini`. Otherwise it uses the fontconfig defaults. Pollen takes only the family from these preferences.

Changing a family also sets that font for compatible apps on this account, including on other desktops. Changing the size shares both fonts. Sizes are points at 96 dpi, as in GTK and Qt, so 12 pt is 16 logical pixels at any display scale. Use the reset button beside a font to inherit its family again. Resetting the page restores previous preferences unless another app changed them.

Pollen sends the current interface font, size and icon theme to Umbriel. With XSETTINGS enabled, Umbriel shares them with compatible X11 apps through Xwayland. Native Wayland apps use their toolkit settings or the Settings portal.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `family` | string | `""` | Name of the font for desktop panels and controls. Leave empty to inherit the interface font. |
| `monospace` | string | `""` | Family used for code and aligned values. Leave empty to inherit the monospace font. |
| `size` | float | `10.0` | Base size of both fonts in points, `8` to `18`. |

## `[shell.keyboard_layout.custom_labels]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `<layout>` | string |  | Short label to show for a full keyboard layout name. |

## `[shell.material]`

Open **Settings → Bars & Panels** and look under **Shared appearance** to adjust **Background opacity** and other appearance settings for all bars, the screen frame and attached panels. Floating panels have [separate controls](panels.md#shell-panel) under **Panels**. Widget colors and backgrounds stay separate.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `background_opacity` | float | `1.0` | Opacity of the theme’s surface color, from `0.0` (transparent) to `1.0` (opaque). |
| `compositor_blur` | bool | `true` | Blur what shows through the background. |
| `outline` | color | `"outline_variant"` | Outline color role or hex color. |
| `outline_width` | float | `0.0` | Outline width in logical pixels (`0` to `20`). `0` hides it. Bars grow by this width, rounded up, on each outlined side. |
| `shadow` | bool | `true` | Cast a shadow along exposed edges. |

If your files or [saved Settings overrides](README.md#which-file-wins) set these keys on individual bars or monitors, move one set to `[shell.material]` and remove the others. Move `frame_thickness` to `thickness` under `[shell.screen_frame]`. Pollen does not transfer these values automatically.

## `[shell.mpris]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `blacklist` | string array | `[]` | Players to exclude from media controls. Use an app ID, a player name or part of its D-Bus name. Case is ignored. |

## `[shell.privacy]`

Microphone indicators appear while an app's input stream is running. Paused streams used to check device formats do not trigger alerts.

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

## `[shell.screen_frame]`

The frame reserves space around each screen even if all [bars](bars.md) are hidden, disabled or absent. The larger reservation wins on each edge. With a 34 px reserved top bar and an 8 px frame, windows start 34 px from the top and 8 px from the other edges. To slide a dock over windows without moving them, set `reserve_space = false` on its bar.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `thickness` | int | `0` | Frame width in logical pixels (`0` to `32`). `0` turns off the frame and its reservation. |
| `radius` | int | `12` | Inside corner radius in logical pixels (`0` to `100`), independent of bar corners and the black screen corner overlay. |

## `[shell.screen_frame.monitor.<selector>]`

To leave the frame off one display, add an override in your file. The first matching entry wins.

```toml
[shell.screen_frame]
thickness = 8

[shell.screen_frame.monitor.DP-1]
thickness = 0
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `match` | string |  | Display connector or a whole word in its description, make, model or serial number. Defaults to the table’s selector. |
| `thickness` | int |  | Override the global thickness for this display (`0` to `32`). Omit to use the global value. |

## `[storage]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `key_file` | string | `""` | Absolute path to a regular file with exactly 64 lowercase hex characters (32 random bytes), optional final LF. |
| `key_source` | enum | `"secret-service"` | Choose where to keep the key used to encrypt saved history. |

## `[keybinds]`

These shortcuts work with [desktop icons](desktop.md#desktopicons), panels and the screenshot tool. Umbriel handles [global shortcuts and hot corners](shortcuts.md).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cancel` | string array | `["Escape"]` | Close the current panel or cancel an action. |
| `category_next` | string array | `["Ctrl+Tab"]` | Move to the next launcher category or Control Center tab. |
| `category_previous` | string array | `["Ctrl+Shift+ISO_Left_Tab"]` | Move to the previous launcher category or Control Center tab. |
| `context_menu` | string array | `["Menu", "Shift+F10"]` | Open the menu for the selected desktop items or the desktop background. |
| `copy` | string array | `["Ctrl+c"]` | Copy the selected items or screenshot region. |
| `cut` | string array | `["Ctrl+x"]` | Cut selected desktop items for moving when pasted. |
| `delete` | string array | `["Delete"]` | Move selected desktop items to Trash immediately or remove the selected item in a panel. |
| `down` | string array | `["Down"]` | Move down in the current selection. |
| `left` | string array | `["Left"]` | Move left in the current selection. |
| `parent_folder` | string array | `["Alt+Up"]` | Go up one folder in the wallpaper gallery. |
| `paste` | string array | `["Ctrl+v"]` | Paste files and folders onto the focused desktop. |
| `rename` | string array | `["F2"]` | Rename one selected desktop item. |
| `right` | string array | `["Right"]` | Move right in the current selection. |
| `save` | string array | `["Ctrl+s"]` | Save the selected region or item to a file. |
| `select_all` | string array | `["Ctrl+a"]` | Select all icons on the focused display or all displays during region screenshot capture. |
| `tab_next` | string array | `["Tab"]` | Move to the next desktop icon or pane. |
| `tab_previous` | string array | `["Shift+ISO_Left_Tab"]` | Move to the previous desktop icon or pane. |
| `up` | string array | `["Up"]` | Move up in the current selection. |
| `validate` | string array | `["Return", "KP_Enter", "space"]` | Activate the selected item or confirm a choice. |
