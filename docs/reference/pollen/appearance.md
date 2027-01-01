---
section: Pollen Desktop
config: pollen
order: 4
icon: book
---

# Wallpaper and theme

Start with the [wallpaper picker](../../wallpaper.md) or [choose a palette](../../colors.md). The theme applies across wallpapers. If the wallpaper supplies the palette, changing the picture updates its colors.

## `[wallpaper]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `directory` | string | `""` | Folder browsed by the picker, launcher provider, and rotation. |
| `directory_dark` | string | `""` | Folder used when the theme mode is Dark. |
| `directory_light` | string | `""` | Folder used when the theme mode is Light. |
| `edge_smoothness` | float | `0.3` | Softness of effect edges, `0.0` to `1.0`. |
| `enabled` | bool | `true` | Draw wallpapers. |
| `fill_color` | color | `""` | Color behind image wallpapers and in uncovered areas for `center` and `fit`. |
| `fill_mode` | enum | `"crop"` | How to frame a picture. Choose `center`, `crop`, `fit`, `stretch`, `repeat` or `span`. |
| `per_monitor_directories` | bool | `false` | Enable `[wallpaper.monitor.<name>]` directory overrides. |
| `sync_transitions` | bool | `true` | All monitors use the same effect and parameters per change. |
| `transition` | enum array | `["fade", "wipe", "disc", "stripes", "zoom", "honeycomb", "vortex", "pixel", "diamond", "golden", "melt", "crt"]` | Set of effects to choose from when changing the background. |
| `transition_duration` | float | `1500.0` | Transition length in milliseconds. |
| `transition_on_startup` | bool | `false` | Fade in the first wallpaper from black at startup. |

## `[wallpaper.default]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `path` | string |  | Initial image for every display. |

## `[wallpaper.automation]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Pick a wallpaper at startup, then every interval, applied to all outputs in sync. |
| `interval_seconds` | int | `1800` | Seconds between changes. |
| `order` | enum | `"random"` | Pick images at random or cycle through them alphabetically. |
| `pause_on_fullscreen` | bool | `false` | Hold rotation while any window is fullscreen. A due switch happens when it leaves fullscreen. |
| `recursive` | bool | `false` | Include subfolders when picking. |

## `[backdrop]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Shade the desktop on the display where a panel opens. Bars and the panel stay clear. |
| `tint_intensity` | float | `0.5` | `0.0` no tint to `1.0` fully opaque tint. |

## `[theme]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `builtin` | string | `"Pollen"` | Name of a bundled palette. |
| `community_palette` | string | `"Oxocarbon"` | Name of a downloaded community palette. |
| `custom_palette` | string | `""` | Name of a file in `~/.config/pollen/palettes` without its extension. |
| `gtk_theme` | string | `""` | Installed GTK theme name or empty to leave the shared preference unmanaged. See [app theming](../../colors.md#help-apps-match-the-desktop). |
| `qt_widget_style` | string | `""` | `"Fusion"` or the `WidgetStyle` key in the `[KDE]` group of an installed `kstyle/themes/*.themerc` file in an XDG data directory. Leave empty for the system default. |
| `qt_color_scheme` | string | `""` | Filename without `.colors` from an XDG `color-schemes/` data directory. Use `"pollen-theme"` for the [Qt template](../../colors.md#help-apps-match-the-desktop) or leave empty for system defaults. |
| `mode` | enum | `"dark"` | Use `dark`, `light` or `auto` for the time of day. |
| `pure_black_dark` | bool | `false` | Use black backgrounds in dark mode. |
| `shell_mode` | enum | `"follow"` | Use `follow` to match apps, or set a separate mode for panels. |
| `source` | enum | `"builtin"` | Choose `builtin`, `wallpaper`, `community` or `custom`. |
| `sync_color_scheme` | bool | `true` | Tell apps whether you prefer light or dark mode. |
| `terminal_colors` | enum | `"palette"` | Use the palette or standard terminal colors. |
| `wallpaper_scheme` | string | `"m3-content"` | Color generation method for wallpaper palettes. |

Palette files in `~/.config/pollen/palettes` use `"version": 3`. Pollen derives the highlight colors from `surface`, `on_surface` and `primary`. Files with `"version": 2` still load, and Pollen ignores their `hover` and `on_hover` values.

### If apps ignore the GTK theme

If the **GTK theme** picker in Settings is disabled, run `gsettings writable org.gnome.desktop.interface gtk-theme` in the same environment you use to launch Pollen Desktop. A missing schema means Desktop needs access to `gsettings-desktop-schemas`. A result of `false` means the preference is locked.

If a GTK 3 Flatpak looks different, check whether its runtime has a [matching theme extension](https://docs.flatpak.org/en/latest/desktop-integration.html#theming). An app can receive the theme name and still fall back to its built-in style when the theme files are missing.

The GTK portal reads the account’s high contrast preference independently of Pollen’s **High contrast** switch. Apps may use their own accent color.

### If Qt apps ignore your colors or widget style

Manual overrides take priority over Pollen’s defaults. Check the current values in a new terminal.

```sh
env | grep -E '^(QT_QPA_PLATFORMTHEME|QT_STYLE_OVERRIDE|KDE_SESSION_VERSION)='
```

With a Qt color scheme selected, Pollen can set `QT_QPA_PLATFORMTHEME=kde` and `KDE_SESSION_VERSION=6`. Your chosen widget style can also appear in `QT_STYLE_OVERRIDE`.

If you set any of these variables yourself (for example, `QT_QPA_PLATFORMTHEME=qt6ct`), remove the override where you defined it. Check your shell startup files, Fish universal variables and [Umbriel’s environment settings](../umbriel/README.md#environment). Sign out, sign back into Pollen and reopen the app from the launcher.

Run `pollen-theme --help` to see how to generate palettes and render templates from the terminal. In Bash, Zsh or Fish, press **Tab** to complete options, built-in palette names and color schemes.

## `[theme.templates]`

Most built-in templates write a separate theme file. Pollen always writes [Umbriel’s colors](../umbriel/borders.md), whichever templates you choose.

The `luciole` and `calculator` templates write separate palettes to `~/.config/luciole/colors.toml` and `~/.config/pollen-calc/colors.toml`. Calculator reads the same [`[colors]` table](../luciole/colors.md#colors) as Luciole in automatic mode. Each template replaces edits to its own file. Turning it off stops updates and keeps the last palette. To restore the built-in colors, turn off the template and move its file aside.

The `qt` template writes `$XDG_DATA_HOME/color-schemes/pollen-theme.colors`. Enabling it leaves the selected scheme unchanged. An empty `theme.qt_color_scheme` inherits the scheme from `kdeglobals` in the XDG configuration directories.

Qt apps also use the [icon theme](shell.md#shell.icon_theme) you choose in **Look & Feel → Appearance** when you select a Qt color scheme or your session already uses `QT_QPA_PLATFORMTHEME=kde`. An explicit choice of another Qt platform theme takes priority. Some apps need to quit completely and reopen to refresh their icons.

With a Qt color scheme selected, Pollen shares the resolved interface and monospace fonts at the desktop text size. This includes inherited font families. An explicit choice of another Qt platform theme leaves the Qt fonts alone.

With Plasma’s Qt 6 platform theme installed, Pollen writes the selected colors, fonts and icon theme to `$XDG_RUNTIME_DIR/pollen-qt/kdeglobals`. Pollen prepends that directory to `XDG_CONFIG_DIRS` for apps in the session. Resetting the last selection removes the file. Plasma keeps its own settings.

Qt’s built-in KDE theme uses the shared `$XDG_CONFIG_HOME/kdeglobals` instead. Pollen backs up the entries it changes. When you reset a selection or install Plasma integration, Pollen restores entries that still match its last write and keeps later edits.

When you select **Pollen** and enable the Qt template, Pollen creates a missing scheme file at sign-in before startup apps launch. Selecting an available scheme supplies `QT_QPA_PLATFORMTHEME=kde` and a default `KDE_SESSION_VERSION=6` unless you specify another Qt platform theme. These defaults remain in effect if Pollen pauses updates to shared colors.

Pollen sends KDE notifications and publishes color changes through the Settings portal. Compatible Qt 6 apps can update live with either platform theme. If you use a custom `portals.conf`, include `org.freedesktop.impl.portal.Settings=gtk;pollen` under `[preferred]`.

The widget style works independently of the template and color scheme. Pollen supplies `QT_STYLE_OVERRIDE` when you select an available style. For all three variables, nonempty environment settings take precedence. Empty values let Pollen supply its defaults.

The Pollen launcher uses new defaults immediately. Sign out and back in to update them for the whole Pollen session, including startup apps and D-Bus services.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `builtin_ids` | string array | `[]` | Built-in templates to apply. |
| `community_ids` | string array | `[]` | IDs of community templates to download, update and apply. |
| `reload_approvals` | string array | `[]` | Automatic reload instructions you approved in Settings. If the instructions change, review them again to resume automatic reloads. |
| `enable_builtin_templates` | bool | `true` | Allow the templates in `builtin_ids` to run. |
| `enable_community_templates` | bool | `true` | Apply the selected community templates. Turning this off stops updates and keeps your selection and generated files. |

## `[theme.templates.user.<name>]`

Use a separate name for each template. Check `output_path` before enabling it. A custom template can replace an existing file.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `input_path` | string |  | File containing the template. |
| `output_path` | string or string array |  | Where to write the result. |
| `reload` | table |  | Reload the app after successful writes change the output, before `post_hook`. |
| `post_hook` | string |  | Command to run after writing the file. |

For the [Kitty example](../../colors.md#use-the-desktop-font-and-colors-in-kitty), save `kitty.in` next to Pollen’s `config.toml` and add this entry to `config.toml`.

```toml
[theme.templates.user.kitty]
input_path = "kitty.in"
output_path = "$XDG_CONFIG_HOME/kitty/pollen.conf"
```

To reload running Kitty instances, add `reload = { process = "kitty", signal = "SIGUSR1" }` to that entry. Only use `SIGUSR1`, `SIGUSR2` or `SIGHUP` when the app documents that signal for reloading. Pollen signals all your processes with that exact name.

For apps with a reload command, use `reload = { process = "example", command = ["example", "reload"] }`. Omit `process` to run the command even when the app is closed. Pollen passes arguments literally without a shell. User templates run without the community approval prompt.

### Template variables

Use these variables for the active desktop preferences, including inherited choices. The `config.*` paths read the saved configuration. When Pollen inherits the interface font, it omits `config.shell.font.family`. Use `{{ font.family }}` to get the family in use.

| Variable | Value |
| --- | --- |
| `{{ font.family }}` | Interface font family |
| `{{ font.monospace }}` | Monospace font family |
| `{{ font.size }}` | Shared text size in logical pixels, rounded to a whole number |
| `{{ font.size_pt }}` | Shared text size in points, such as 10 |
| `{{ icon_theme }}` | Desktop icon theme name |
| `{{ cursor.theme }}` | Umbriel’s pointer theme or the session default |
| `{{ cursor.size }}` | Pointer size in logical pixels |
| `{{ gtk.theme }}` | GTK theme name |

When a preference changes, Pollen refreshes the templates that read it, even if the palette stays the same. Pointer changes made in Settings take effect immediately. Changes made directly in Umbriel can take up to a minute to reach templates.

After editing a template file, run `pollen-msg templates-apply` to reapply all enabled templates, including their hooks.
