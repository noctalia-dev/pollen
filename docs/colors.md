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

## Customize interaction colors

Pollen uses the text color to highlight the item under the pointer. Selected items keep a tint of the primary color. A ring in the secondary color marks the keyboard target.

Custom palettes use `"version": 3`. Pollen derives these highlights from `surface`, `on_surface` and `primary`. Files with `"version": 2` still load, and Pollen ignores their `hover` and `on_hover` values.

## Help apps match the desktop

Turn on **Sync app color scheme** so apps that follow the system preference can switch between light and dark.

Open **Settings → Look & Feel → App theming** and select the apps that should follow your palette. Hover over an app to see which files Pollen writes. Some apps need you to select the new theme in their own settings.

**GTK 3** and **GTK 4** add one import line to your `gtk.css` and remove it when you turn them off. If the adw-gtk3 theme is installed, Pollen selects it so GTK 3 apps can use your colors. Restart open GTK apps to see the change. Some community templates, such as Thunar, extend a GTK template and only apply while it’s on.

For more apps, choose **Add template** under **Community templates**. Search by app or category, then check the files and commands before you add it. Open **Setup instructions** to see what the app needs.

Community templates can replace files and run scripts as you. Pollen downloads updates automatically, including changes to scripts. Added templates work offline. Removing a template stops future updates and runs its cleanup command if it has one. It doesn’t restore overwritten files.
