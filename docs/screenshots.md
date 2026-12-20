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

With **Confirm region** on, press **Ctrl+C** to copy or **Ctrl+S** to save. **Enter** and **Space** use your usual destinations. Enable **Skip editor on copy or save** to send the selection directly. These shortcuts leave any configured pipe command in place.

Under **Settings → System → Screenshots → Capture area**, **Show region hint** and **Show region dimensions** control Umbriel’s selector. They also affect standalone region captures.

Turn on `remember_last_region` in [Screenshots](reference/activity.md#shell-screenshot) to start with your last selection, even after pressing **Esc**. Drag inside the box to move it or drag an edge to resize it.

Screen capture requires Umbriel with `umbriel-screen-capture-v1`. You can still open an existing image with `pollen-msg annotate <path>` without capture support.

## Choose a screen

Right-click **Screenshot** and choose **Fullscreen**. If you have more than one display, click anywhere on the screen you want to capture.

To include all your screens in one image, start a region capture and press **Ctrl + A**.

## Pick a color

Run `pollen-msg color-pick` to freeze the screen. The magnifier shows the pixel’s hex and RGB values. Scroll to zoom in or out. Move the pointer to a color and use the arrow keys to adjust by one pixel. Hold **Shift** to move ten pixels. Click or press **Enter** to copy the hex value. Press **Esc** to cancel.

## Mark up a picture before sharing

Turn on the editor in **Settings → Screenshot → Annotation**. After you take a screenshot, make your changes and choose **Done**. To start over, press **Ctrl + R** and select a new area.

Run `pollen-msg screenshot-annotate` to freeze every display at its own resolution. To draw over the live desktop, run `pollen-msg annotate` and press **Z** when you want to freeze it. **Ctrl + W** captures the window that had focus when the editor opened.

You can change the **Save Folder** in **Settings → Screenshot**. If pasting a capture doesn’t work, check that copying is enabled there and that [clipboard history](clipboard.md) is on.
