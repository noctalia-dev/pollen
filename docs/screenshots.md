---
section: Everyday tasks
order: 1
icon: screenshot
label: Take a screenshot
references:
  Screenshots: reference/activity.md#shell-screenshot
---

# Take a screenshot

Capture just the part you want to share, a single display or the entire desktop. By default, a copy goes to your Pictures folder and to the clipboard.

## Capture part of the screen

1. Click **Screenshot** on the bar. If it’s missing, [add the widget](bar.md).
2. When the screen dims, drag a box around the area you want. Release the mouse button to capture it.
3. If the box stays on screen, drag its edges to adjust it and press **Enter**. Press **Esc** to cancel.
4. Click the notification to open the saved picture, or paste it into a message.

For a keyboard shortcut that opens the editor, bind `spawn pollen-msg screenshot-region --annotate` in Umbriel. Umbriel draws the selector and Pollen handles the picture. The direct `screenshot-region` action uses Umbriel’s own save and clipboard settings.

Turn on `remember_last_region` in [Screenshots](reference/activity.md#shell-screenshot) to start with your last selection, even after pressing **Esc**. Drag inside the box to move it or drag an edge to resize it.

If the compositor doesn’t offer `umbriel-screenshot-v2`, Pollen draws its own selector. The region modifier, border and dimming settings apply to Pollen’s selector.

## Choose a screen

Right-click **Screenshot** and choose **Fullscreen**. If you have more than one display, click anywhere on the screen you want to capture.

To include all your screens in one image, start a region capture and press **Ctrl + A**.

## Mark up a picture before sharing

Turn on the editor in **Settings → Screenshot → Annotation**. After you take a screenshot, make your changes and choose **Done**. To start over, press **Ctrl + R** and select a new area.

You can change the **Save Folder** in **Settings → Screenshot**. If pasting a capture doesn’t work, check that copying is enabled there and that [clipboard history](clipboard.md) is on.
