---
section: Personalize
order: 6
icon: grid
label: Arrange desktop icons
references:
  Desktop icons: reference/pollen/desktop.md#desktopicons
---

# Arrange icons on the desktop

Your desktop shows the files in your Desktop folder. If you don’t see any, right-click the desktop and choose **Show Desktop Icons**.

## Add something to the desktop

Right-click an app in the launcher and choose **Add to Desktop** to copy its `.desktop` file into this folder. The shortcut takes the first free cell on the preferred display. Pollen numbers duplicate filenames and keeps the app's display name. You can rename the copy independently of the installed app.

With desktop icons enabled, right-click empty space and choose **New Folder…**, **Paste** or **Paste as Link**. Pollen places the new items near the click on that display.

Use **Cut** or **Copy** on selected icons, then paste in a file manager. You can also paste local files and folders from a file manager onto the desktop.

Drag local files or folders onto the desktop and choose **Create Link Here**, **Copy Here** or **Move Here**. The available actions depend on the source app. To skip the menu, hold **Ctrl+Shift** to link, **Ctrl** to copy or **Shift** to move as you drop. Press **Esc** to cancel.

If a name is taken, Pollen numbers the new copy or link. For a move, it leaves the original in place and reports the conflict. When you drag icons into another app, that app handles the drop.

A small arrow marks a symbolic link. Opening it opens the original. If you move or rename the original, the link may stop working. **Paste as Link** leaves the original in place even after **Cut**.

## Select and move icons

Click an icon to select it and see its full name. Hold **Ctrl** and click individual icons to add them to the selection or remove them. You can also drag a rectangle from empty space to select several. Click empty space to clear the selection.

Drag any selected icon to move the selection, even to another display. The selection snaps to the nearest free space where it fits. Turn on **Show insert hint** to preview that position while dragging.

Use the [keyboard shortcuts](shortcuts.md#work-with-desktop-icons) to navigate and manage icons on the focused display. Press **Menu** or **Shift + F10** to open the selection’s menu. With nothing selected, the desktop background menu opens instead. Each menu shows the first shortcut assigned to each action.

Right-click empty space and choose **Arrange by Name** to sort icons once on that display, folders first. You can move them again afterwards.

Choose **Lock Icon Positions** in the same menu to prevent dragging icons between cells or displays. This also locks group names and membership and disables **Arrange by Name**. You can still select icons, drag files into apps and add new items to the desktop.

## Group icons

To group icons, hold one or more icons over another icon until a preview appears, then release. Drop more icons onto the group the same way. Grouping changes only the desktop layout. All files stay in the Desktop folder.

Click a group to open it. Click an item to open it or right-click for file actions. Drag an item within the group to preview its new position. Release to save the order.

Drag an item outside the panel to put it back on the desktop. The group dissolves when one item remains. Right-click the group and choose **Ungroup** to separate all its icons.

Click the group title or pencil to rename it in place. Press **Enter** or click away to save, or press **Esc** to keep the previous name. You can also use **Rename** from the group menu or press **F2**.

## Change the icon size

Hold **Ctrl** and scroll up or down over an icon or empty desktop space to switch between small, medium and large icons. This changes **Icon size** on all displays.

## Open, rename or remove an icon

Double-click an icon to open it. Pollen launches an app shortcut only if it’s marked executable and nobody else can edit it. Otherwise it shows the shortcut in the file manager.

Right-click an icon to open it, show it in the file manager, rename it, move it to Trash or see its properties. When you select several files, right-click one of them to act on the selection. If the selection includes a virtual group, right-click acts only on the icon you clicked.

**Rename** works on one item at a time and keeps its position. For shortcuts, enter the new label without `.desktop`. Pollen updates both the label and the filename. Rename is unavailable for linked or read-only shortcuts.

**Remove from Desktop** moves only the shortcuts to Trash. Linked files and folders stay in place, and apps stay in the launcher. This action appears when every selected item is a symbolic link or a shortcut to an installed app. Other selections show **Move to Trash**.

Both actions move items to Trash immediately. If an item can't be trashed, Pollen leaves it in place and shows an error. To hide all icons without moving files, turn off **Show Desktop Icons**.

## Use icons on several screens

New icons appear on your preferred display. When you drag an icon to another display, it stays there even if you change your preference. If you disconnect that display, Pollen moves its icons to an available screen and restores their positions when you reconnect it.
