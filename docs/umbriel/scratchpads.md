---
program: Umbriel
section: Window management
order: 60
icon: window
---

# Scratchpads

Keep a terminal or a notes window within reach without leaving it on a workspace. Umbriel stores scratchpad windows separately on each display.

## Store a window

Focus the window you want to keep handy and press `Mod+Shift+Space`. It disappears from the current workspace but stays open.

## Show and hide

Press `Mod+Space` to bring up the scratchpad, then press it again to hide it. All the stored windows appear together. Use `Mod+Tab` to cycle through them.

You can also open an empty scratchpad and launch an application directly into it.

## Restore a window

Show the scratchpad, focus the window, and press `Mod+Ctrl+Space`. Umbriel sends it back to its saved display and workspace.

## Show one at a time

Add these [keyboard bindings](keybinds.md#change-a-binding) if you prefer to step through individual windows.

```toml
[keybinds]
"Mod+Alt+Space" = "scratchpad-window-show-next"
"Mod+Alt+Shift+Space" = "scratchpad-window-show-previous"
```
