---
section: Personalize
order: 3
icon: palette
label: Colors and dark mode
references:
  Theme: reference/appearance.md#theme
  App templates: reference/appearance.md#theme-templates
---

# Change colors and switch to dark mode

Choose a light or dark background for menus and panels, then pick the colors you’d like to see on buttons and selected items.

## Switch between light and dark

1. Open **Settings → Look & Feel → Appearance → Color & Style**.
2. Choose **Light** or **Dark** under **Color mode**. Choose **Automatic** to change with the time of day.
3. If you choose **Automatic**, [set your location or pick a schedule](weather.md) so the desktop knows when to switch.

To keep the bar dark when apps switch to light mode, choose **Dark** under **Desktop color mode**.

## Match the wallpaper

Set **Palette source** to **From wallpaper**. Use **Color extraction** to try different schemes with the same [background](wallpaper.md), such as **Vibrant** or **Muted**. If you’d rather keep the colors when the picture changes, select a built-in palette instead.

For more choices, set **Palette source** to **Community** and pick one under **Community palette**. Browsing needs an internet connection. A palette you’ve used stays available offline.

## Use your own palette

Put your palette files in `~/.config/pollen/palettes`. Set **Palette source** to **Custom** and pick one under **Custom palette**.

## Customize interaction colors

Pollen uses the text color to highlight the item under the pointer. Selected items keep a tint of the primary color. A ring in the secondary color marks the keyboard target.

Custom palettes use `"version": 3`. Pollen derives these highlights from `surface`, `on_surface` and `primary`. Files with `"version": 2` still load, and Pollen ignores their `hover` and `on_hover` values.

## Help apps match the desktop

Turn on **Sync app color scheme** to share your light or dark preference with apps. Pollen uses **Color mode** even when **Desktop color mode** differs. Turning sync off leaves the last preference in place.

Flatpak apps can read the preference through the [Settings portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Settings.html). Apps that listen for changes can switch immediately. Reopen other apps to pick up the change.

The GTK portal reads the account’s high contrast preference independently of Pollen’s **High contrast** switch. Apps may use their own accent color.

In **Settings → Look & Feel → App theming**, the **GTK theme** picker shows your account’s current theme until you choose one in Pollen. Light and dark themes appear separately. Changing the desktop color mode keeps your selection.

This choice affects compatible apps on other desktops using the same account. Reset restores your previous preference unless another app changed it. The picker then follows your account again. Some apps need a restart. Libadwaita apps use their own style.

If a GTK 3 Flatpak looks different, check whether its runtime has a [matching theme extension](https://docs.flatpak.org/en/latest/desktop-integration.html#theming). An app can receive the theme name and still fall back to its built-in style when the theme files are missing.

If the picker is disabled, run `gsettings writable org.gnome.desktop.interface gtk-theme` in the same environment you use to launch Pollen Desktop. A missing schema means Desktop needs access to `gsettings-desktop-schemas`. A result of `false` means the preference is locked.

Choose **Qt widget style** to change how Qt apps draw buttons, menus and other controls. Try **Fusion** or an installed style such as **Breeze** or **Darkly**. Apps that use their own style or lack the matching plugin may look different.

**Qt color scheme** controls colors independently of the widget style. It shows your inherited KDE color scheme until you choose one in Pollen. To follow the desktop palette, enable **Qt** under **Built-in templates**, then select **Pollen** in the picker, even if it already appears as the inherited scheme. Turning off the template leaves the last generated colors available.

Choosing a scheme also applies your **Interface font**, **Monospace font** and **Text size** to compatible Qt apps. In apps with their own color scheme setting, choose the system default to follow Pollen. Many Qt 6 apps update their colors while open. If an app keeps its old colors or fonts, reopen it from the Pollen launcher.

With Plasma’s Qt 6 integration installed, Pollen keeps its choices separate from your Plasma desktop. Otherwise, they also affect KDE colors and fonts on other desktops on this account.

Reopen apps after changing the widget style. Sign out and back in to update the launch defaults for terminals, compositor shortcuts, startup apps and D-Bus services.

Choose **System default** to restore your previous colors and fonts. Pollen keeps edits made by other apps. If another app changes your KDE colors, choose **System default** and select your scheme again to resume color updates.

Under **Built-in templates**, select the apps that should follow your palette. Hover over an app to see which files Pollen writes. Some apps need you to select the new theme in their own settings.

**GTK 3** and **GTK 4** add one import line to your `gtk.css` and remove it when you turn them off. These templates leave the GTK theme selection alone. To see the palette in GTK 3 apps, choose a theme that reads these colors, such as `adw-gtk3`. Some community templates, such as Thunar, extend a GTK template and only apply while it’s on.

For more apps, choose **Add template** under **Community templates**. Choose **Refresh** to check for new templates without waiting for the hourly cache to expire. Search by app or category, then check the files and commands before you add it. Open **Setup instructions** to see what the app needs.

Community templates write theme files. Some apps need you to select the theme or add an include once. Check the output paths before adding a template: Pollen replaces those files on updates. Added templates work offline.

Automatic reload is optional. Pollen sends a signal or runs the command you approve when the generated content changes. Commands run as you. If an update changes the reload instructions, Pollen keeps generating files but waits for your approval before reloading again.

Removing a template stops updates and leaves the generated files in place. Switch themes or remove the include in the app before deleting those files.

### If Qt apps ignore your colors or widget style

Manual overrides take priority over Pollen’s defaults. Check the current values in a new terminal.

```sh
env | grep -E '^(QT_QPA_PLATFORMTHEME|QT_STYLE_OVERRIDE|KDE_SESSION_VERSION)='
```

With a Qt color scheme selected, Pollen can set `QT_QPA_PLATFORMTHEME=kde` and `KDE_SESSION_VERSION=6`. Your chosen widget style can also appear in `QT_STYLE_OVERRIDE`.

If you set any of these variables yourself (for example, `QT_QPA_PLATFORMTHEME=qt6ct`), remove the override where you defined it. Check your shell startup files, Fish universal variables and [Umbriel’s environment settings](reference/configuration.md#environment). Sign out, sign back into Pollen and reopen the app from the launcher.

## Use the desktop font and colors in Kitty

Save this template as `~/.config/pollen/kitty.in`. It follows your monospace font, text size and palette.

```ini
font_family {{ font.monospace }}
font_size {{ font.size_pt }}
foreground {{ colors.on_surface.default.hex }}
background {{ colors.surface.default.hex }}
```

Add the [Kitty template entry](reference/appearance.md#theme-templates-user-name) to Pollen’s configuration. Add `include pollen.conf` at the end of `kitty.conf` and reload Kitty to use the generated file. Keep your own edits in `kitty.conf` so they survive the next update.
