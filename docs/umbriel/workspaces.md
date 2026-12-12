---
program: Umbriel
section: Window management
order: 40
icon: stack
---

# Workspaces

Each monitor has its own set of workspaces. In Umbriel you can let that set grow as you open windows or keep a fixed list of destinations.

## Switch workspaces

Use `Mod+2` to visit the second workspace on the focused monitor. Add Shift to take the focused window with you. To see the windows before choosing a workspace, open the [overview](workspaces-overview.md).

## Dynamic workspaces

Umbriel keeps an empty workspace at the end of the list. Move a window there and a fresh workspace appears after it. Empty workspaces without names disappear once you leave them.

To keep at least three workspaces on a [display](outputs.md), use its connector name in your [configuration](configuration.md).

```toml
[output.DP-1]
workspaces = "dynamic"
min_workspaces = 3
```

## Fixed workspaces

For a predictable order, list names instead. An empty named workspace stays in place. With this list, `Mod+2` always selects CHAT on this monitor.

```toml
[output.DP-1]
workspaces = ["WEB", "CHAT", "VIDEO"]
```

You can also use a number such as `workspaces = 5` for five unnamed workspaces.
