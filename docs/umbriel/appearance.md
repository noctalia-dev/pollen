---
program: Umbriel
section: Configuration
order: 100
icon: palette
---

# Appearance

Adjust window borders, corner shapes, and focus colors in Umbriel. A visible focus border makes it easier to tell which window will receive keyboard input.

## Window shapes

Find the appearance section of your [configuration file](configuration.md). Try a three-pixel border and a larger corner radius.

```toml
[appearance]
border_width = 3
corner_radius = 14
```

## Focus color

Use a bright inner border for the active window and a quieter border for the others. Move focus with `Mod+Left` and `Mod+Right` to compare them.

```toml
[colors.border]
focused = "#FD9900"
unfocused = "#656565"
outer = "#1B1B1B"
```

Colors accept six hexadecimal digits for red, green, and blue, with two optional digits for opacity.

## Overview badges

Change the shortcut badge color independently of the window borders. Press `Mod+O` to see the result in the [overview](workspaces-overview.md).

```toml
[colors.overview]
badge = "#F3CB8E"
```
