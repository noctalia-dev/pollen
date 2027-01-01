---
section: Overview
order: 1
icon: book
label: Configuration files
---

# Configuration files

Pollen Desktop, Umbriel, the sharing portal and Luciole each read their own files. Use this reference to write them by hand or generate them with a tool such as Nix. For help using the desktop, see the [guides](../README.md).

## Which file do I edit?

| Component | What it controls | File to edit |
| --- | --- | --- |
| [Pollen Desktop](pollen/README.md) | Bars, dock, panels, notifications, wallpaper, desktop theme | `~/.config/pollen/config.toml` |
| [Umbriel](umbriel/README.md) | Windows, layouts, workspaces, displays, input, global shortcuts | `~/.config/umbriel/config.toml` |
| [Portal](portal/README.md) | Share picker, frame rate limit, screenshot commands | `~/.config/xdg-desktop-portal-umbriel/config.toml` |
| [Luciole](luciole/README.md) | File views, file handling and file manager shortcuts | `~/.config/luciole/config.toml` |
| [Luciole colors](luciole/colors.md) | File manager palette | `~/.config/luciole/colors.toml` |

## Read the tables

Each table lists a key’s type and built-in default. Types use TOML terms; `enum` takes one of the values named in the description, and `color` takes a color role or a hex value. An empty default means the key is unset until you add it.

Select the file path at the top of a reference page to copy it. Press **Ctrl + K** to look up a key. Try `clipboard_auto_paste` or include the table name with `shell.clipboard_auto_paste`.
