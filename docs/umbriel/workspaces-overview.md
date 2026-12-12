---
program: Umbriel
section: Window management
order: 50
icon: grid
---

# Overview

The Umbriel overview shows your workspaces together. Use it to find a window, jump to it, or move it to another workspace.

## Open the overview

Press `Mod+O` or swipe with four fingers on a touchpad. Scroll vertically to move between workspaces, or hold Shift while scrolling to pan sideways.

## Select a window

Click a preview or type the shortcut shown on it. If there are more windows than shortcut keys, some previews show a sequence of keys. Backspace removes the last key you typed.

Escape clears an unfinished sequence. Press it again to close the overview.

## Rearrange windows

Drag a window onto a different workspace preview. With [dynamic workspaces](workspaces.md#dynamic-workspaces), you can also drop it into a gap to create a workspace there.

## Adjust the preview size

The `zoom` setting ranges from `0.1` to `0.75`. Raise it to make previews larger, or lower it to fit more workspaces on screen.

```toml
[overview]
zoom = 0.6
shortcuts = true
```
