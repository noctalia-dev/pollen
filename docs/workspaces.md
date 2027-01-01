---
section: Apps and windows
order: 3
icon: layers
label: Use workspaces
references:
  Workspaces: reference/umbriel/workspaces.md#workspaces
  Workspace indicator: reference/pollen/bar-widgets.md#widget-workspaces
  Workspace layout: reference/pollen/bar-widgets.md#widget-workspacelayout
---

# Keep different tasks on separate workspaces

A workspace is a group of windows you can switch to together. For example, you can keep a video call on one workspace and open your notes on another.

## Move a window to another workspace

1. Open the overview with **Super + O** if you use [Umbriel’s sample shortcuts](shortcuts.md).
2. Find the window you want to move and drag it onto another workspace preview.
3. Click the window to work there. Your other windows stay where you left them.

If the desktop creates workspaces as you go, drop the window in a gap between previews to make a new workspace.

![Workspace previews in the overview. Drag a window onto the workspace where you want to use it.](assets/workspaces-overview.webp)

## Switch without moving a window

Click a workspace on the bar. With Umbriel’s usual shortcuts, **Super + 2** switches to the second workspace on the current screen. **Super + Shift + 2** takes the active window there with you.

## Change the layout from the bar

[Add the **Workspace layout** widget](bar.md) and scroll over it to cycle through Scrolling, Dwindle, Master and Stacking. Click the widget to pick a layout directly. The change applies to the focused workspace until Umbriel reloads its configuration.

The panel shows the focused window and the actions available for it. You can minimize a floating window when it’s unpinned and outside fullscreen. Choose a workspace to switch to it, or use the buttons beside its name to move the window or a scrolling column there.

The panel attaches to the bar by default. Change its [position and style](reference/pollen/panels.md) under **Settings → Bars & Panels → Panels**. To keep the controls visible over a fullscreen window, set **Show over fullscreen apps** to **With panels** on the bar.

When a shortcut activates a submap, the widget shows a keyboard icon and, on horizontal bars, the submap name. To see a brief popup when you enter, switch or leave a submap, turn on **Submap** under **Settings → Desktop → On-screen display**. This works even without the widget.

## Tell workspaces apart

Middle-click the workspace indicator on the bar to open its settings. Choose numbers or names for the labels. If you have named your workspaces and a name is cut short, hover over it to read the full name.

If the indicator is missing, [add it to the bar](bar.md).
