---
program: Umbriel
section: Getting started
order: 20
icon: keyboard
---

# Keyboard shortcuts

Use the keyboard to focus a window, move it to a different workspace, or bring up the overview in Umbriel.

## Find the modifier key

Umbriel calls the main modifier `Mod`. In a regular session this means Super, often marked with a Windows logo. In a nested session it means Alt.

## Common shortcuts

These bindings come from the [packaged configuration](https://github.com/noctalia-dev/umbriel/blob/main/examples/config.toml).

| Shortcut | Action |
| --- | --- |
| `Mod+Return` | Open kitty |
| `Mod+Q` | Close the focused window |
| `Mod+Arrow` | Focus a neighboring window |
| `Mod+F` | Toggle fullscreen |
| `Mod+T` | Toggle floating |
| `Mod+O` | Open or close the [overview](workspaces-overview.md) |
| `Mod+1` through `Mod+9` | Switch workspace on the focused monitor |
| `Mod+Shift+1` through `Mod+Shift+9` | Move the window to a workspace and follow it |

## Change a binding

In the `[keybinds]` section of your [configuration file](configuration.md), set the action for the key combination you want to use. For example, to open the overview with `Mod+I`, add this line to the section.

```toml
"Mod+I" = "overview-toggle"
```

Save the file and test the new binding. Remove the old `Mod+O` entry if you want to free it for another action.
