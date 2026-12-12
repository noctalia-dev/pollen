---
program: Umbriel
section: Window management
order: 30
icon: layout
---

# Window layouts

A layout decides how windows share the space on one workspace. Choose a default for Umbriel or give a particular monitor its own layout.

## Compare layouts

| Layout | How windows fit |
| --- | --- |
| **Stacking** | Drag windows freely and let them overlap. |
| **Scrolling** | Keep windows in columns and scroll sideways as you change focus. |
| **Dwindle** | Split the focused tile in two whenever you open a window. |
| **Master** | Keep your main window large and stack the others alongside it. |

Standalone Umbriel starts in scrolling mode. Pollen uses stacking by default.

## Set a default

Open your [configuration file](configuration.md). To try overlapping windows, change the mode in the layout section.

```toml
[layout]
mode = "stacking"
```

For a tiled layout, try `"dwindle"` or `"master"`. Set `mode` back to `"scrolling"` to return to a strip of columns.

## Set a monitor layout

A large external display can keep your editor beside a stack of reference windows, while your laptop uses the global layout. Replace `DP-1` with your [monitor name](outputs.md#find-your-displays).

```toml
[output.DP-1.layout]
mode = "master"
```

This applies to new [dynamic workspaces](workspaces.md#dynamic-workspaces) on that display too.
