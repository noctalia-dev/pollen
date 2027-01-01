---
section: Getting started
order: 6
icon: book
label: Solve common problems
references:
  Pollen files: reference/pollen/README.md#which-file-wins
  Umbriel checks: reference/umbriel/README.md#check-your-changes
  Luciole files: reference/luciole/README.md#which-file-wins
---

# Solve common desktop problems

Start with what you see on screen. If you just changed a setting, try [resetting that page](settings.md#undo-your-changes).

## An app is open but I can’t see it

Look for the window in the [launcher](windows.md), then check [other workspaces](overview.md). If you’ve hidden the window in a [scratchpad](scratchpads.md), open that scratchpad to see it again.

## A shortcut works in one place but not another

Click inside the window you want to control. A shortcut for a [desktop panel](shortcuts.md) may do something different in an app. In Luciole, press **F1** to see its active shortcuts. For shortcuts that work across the desktop, see [global shortcuts](reference/umbriel/shortcuts.md).

## The bar or panels have stopped responding

[Restart the desktop](recovery.md) without closing your apps.

## I’m missing a preview or a place in Luciole

- If the sidebar is hidden, press **F9**. For the preview, press **F8** or widen the window.
- If only some types of files lack previews, check whether your system has support for those formats. Video previews use FFmpeg and PDF previews use the Poppler utilities.
- If **Recent**, **Trash** or [network folders](file-network.md) are missing together, check that your system has the GVfs file services installed.

## My changes seem to be ignored

If you edit files by hand, check [which file the option belongs in](reference/README.md#which-file-do-i-edit). A value you saved through Settings can take priority over a value in your file.
