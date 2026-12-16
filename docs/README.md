---
section: Getting started
label: Introduction
icon: book
order: 1
versions: []
configFiles:
  pollen: ~/.config/pollen/config.toml
  umbriel: ~/.config/umbriel/config.toml
  luciole: ~/.config/luciole/config.toml
  luciole-colors: ~/.config/luciole/colors.toml
programs:
  - folder: .
    name: Pollen
    sections: [Getting started, Panels, Everyday use, Personalize]
  - folder: umbriel
    name: Umbriel
    sections: [Getting started, Layouts, Workspaces, Windows, Rules, Displays and input, Appearance, Advanced]
  - folder: luciole
    name: Luciole
    sections: [Getting started, Browsing, Files, Customizing]
  - folder: preview
    name: Preview
    compact: true
    sections:
      - Getting started
      - Apps and windows
      - Everyday tasks
      - Files and folders
      - Working with files
      - Devices and power
      - Personalize
      - Pollen reference
      - Umbriel reference
      - Luciole reference
---

# Welcome to Pollen

Pollen is an open source desktop environment for Linux. It brings window management, panels and a launcher, and a file manager together on Wayland.

## Start here

Open an app, choose a window layout, or find your files with Luciole.

- [Quick start](quick-start.md "Log in, open apps and arrange windows.")
- [App launcher](launcher.md "Find apps and switch between windows.")
- [Window layouts](umbriel/layout.md "Compare stacking, scrolling, and tiling.")
- [Browsing files](luciole/getting-started.md "Find your way around Luciole.")
- [Keyboard shortcuts](umbriel/keybinds.md "Move between windows without a mouse.")
- [Theme and colors](theme.md "Pick a palette and light or dark mode.")

## What Pollen includes

- **Panels and tools**: the [bar](bar.md), dock, launcher, notifications and [control center](control-center.md).
- **Umbriel** arranges [windows](umbriel/layout.md) and manages [workspaces](umbriel/workspaces.md) on each display. Pollen starts with overlapping windows; you can turn on tiling when you want it.
- **Luciole** lets you browse files in tabs and [compare two folders](luciole/tabs-and-windows.md) side by side.

## Get involved

Explore the [Pollen repository](https://github.com/noctalia-dev/pollen) to follow development, read the architecture, or contribute a guide.
