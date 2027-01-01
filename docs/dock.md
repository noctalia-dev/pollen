---
section: Apps and windows
order: 4
icon: dock
label: Use the dock
references:
  Dock: reference/pollen/bar-widgets.md#widget-dock
  Bar placement: reference/pollen/bars.md#bar-name
---

# Keep favorite apps in the dock

Open an app from the launcher at the bottom of the screen. Its icon appears beside the launcher. Pin it there to keep the shortcut after you close the app.

## Put your favorites in order

1. Right-click the app’s icon in the dock and choose **Pin**.
2. Press and hold the pinned icon until you can drag it.
3. Drag along the dock. When the other icons move aside, release the button.

Release outside the dock to cancel. Only pinned icons move. The [launcher](apps.md) keeps its own favorites.

## Preview open windows

Hover over an app to see its open windows. Click a preview to switch to that window or restore it. Click **×** beside the title to close just that window.

Previews follow the dock’s edge. Top and bottom docks show rows. Left and right docks fill the column nearest the dock first, then add columns toward the center of the screen. Previews usually wrap after four windows. Scroll to see any windows that don’t fit.

Previews update while you’re looking at them. If a window can’t be captured, you can still use its title to pick it.

Open **Settings → Bars & Panels → Bars**, select the bar and choose **Dock** under **Widgets**. Set **Preview Size** to **Small**, **Medium** or **Large**. Turn off **Live Window Previews** to keep text tooltips on that dock.

## Bring back a minimized window

When you minimize a floating window, it shrinks into its Dock icon on the same display. Restoring it plays the animation in reverse. If the icon is out of view, Umbriel uses the bottom center of the display.

Look for a small dash under the app. It means all its windows are minimized. Click the icon to bring one back. If the app has several windows, click again to cycle through them or right-click and choose **Restore** for a specific window.

## See windows by workspace

In **Settings → Bars & Panels → Bars**, choose the bottom bar and select **Dock** under **Widgets**. Turn on **Group by workspace**. Click a workspace label to switch to it. To see a separate icon for every window, turn off **Combine by app**.

Favorites stay at the front. For example, if your browser has two windows on one workspace and one on another, its pin reaches all three. **Close All** on the browser icon inside the first group closes only those two.

For numbered tags without group outlines, turn off **Workspace Background**, set **Workspace Label** to **Number** and turn on **Label Badge**. Choose **Corner**, **Centered on Edge** or **Inside** under **Workspace Label Placement**. The number follows the workspace’s position, even if it has a name.

## Use the dock on a slim bar

[Add Dock to the top bar](bar.md#add-or-move-a-widget). Its icons stay small by default. Remove Dock from the bottom bar if you only want it at the top. The launcher is a separate widget.

Compact docks keep a margin above and below even without a background. Raise the widget’s **Scale** for larger icons, which use up that margin when the background is off. With the background on, icons stay inside it: raise the bar’s [widget background thickness](reference/pollen/bars.md#bar-name-widgetbackground) to give them more room.

With **Appearance** set to **Auto**, the magnification and shadow controls appear only when the icons have room for magnification. Choose **Magnified** to use those effects on a slim bar.
