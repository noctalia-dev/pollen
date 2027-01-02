---
section: Personalize
order: 5
icon: layout
label: Add desktop widgets
references:
  Desktop widgets: reference/pollen/desktop.md#desktopwidgets
  Grid: reference/pollen/desktop.md#desktopwidgets-grid
---

# Put a clock or calendar on the desktop

Desktop widgets sit over your wallpaper. They stay in place when you open and close apps. For something you can see while a window covers the desktop, [use the bar](bar.md) instead.

## Place a widget

1. Right-click the desktop and choose **Edit Mode**, or choose **Enter edit mode** in **Settings → Desktop**. The editor covers your windows without moving them.
2. In **Desktop**, choose a widget, such as a clock, and click **+**. If desktop widgets are disabled, you can still edit [Bars](bar.md) and [Control Center](controls.md#customize-home).
3. Drag the widget into place. Drag a corner to resize it, or drag the outer ring to rotate it.
4. Choose **Done** or press **Esc** to save all changes in Edit Mode. Choose **Cancel** to discard them.

Click a widget to select it. Right-click or double-click it to open its settings. Click empty space to dismiss them. Leave the editor before trying to press a button on the widget.

## Line up several widgets

Press **G** to turn the grid on or off. Hold **Shift** while dragging to ignore the grid for a moment.

To move several items together, hold **Ctrl** and click each one, then drag the selection. You can also draw a box around them on empty desktop space.

## Keep widgets in place across screens

Drag a widget to another screen to move it there. The editor picks an anchor when you drop it. Choose a corner to keep a widget near those edges, or the center to keep a clock centered.

Each desktop layout remembers the logical screen size when you first place a widget on that monitor. Going from 3840×2160 to 2560×1440 scales widgets, text and distances from their anchors to two thirds of their original size. You can edit at either resolution.

If you rotate the screen or change its shape, widgets keep their proportions and stay anchored. They may no longer line up with the wallpaper.

A new monitor starts empty. If you unplug a monitor, its widgets wait for it to return. You can reassign them in the editor. If Pollen can’t tell monitors apart, new widgets are **port-bound**: another monitor plugged into that port gets the same widgets.

## Switch layouts

Choose **Desktop layout** to switch layouts, create an empty layout or duplicate the current one. A layout holds desktop widgets for all screens, including disconnected monitors. It doesn’t include bars. Changing the wallpaper doesn’t switch layouts.

Switching layouts or selecting **Bars** or **Control Center** keeps your unsaved edits. Select **Desktop** to return.

You can rename or delete layouts you created in the editor, except `default`. Deleting the active layout switches back to `default`.

## Start over

Select a widget and choose **Reset settings** to undo its custom styling. Press **Delete** to remove a widget you added in the editor. For widgets defined in your configuration file, **Reset settings** goes back to the file’s settings and **Reset widget** also restores its position. You can also hide them.

If saving fails or a layout you edited changed outside the editor, your edits stay visible. Retry the save or choose **Cancel** to discard all changes in Edit Mode.
