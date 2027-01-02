---
section: Everyday tasks
order: 1
icon: screenshot
label: Screenshots and recordings
references:
  Screenshots: reference/pollen/activity.md#shell-screenshot
  Screen recording: reference/pollen/activity.md#shell-recording
---

# Take a screenshot or record your screen

Capture just the part you want to share, a single display or the entire desktop. Screenshots go to your Pictures folder and the clipboard by default. To save a video, [record your screen](#record-your-screen).

## Capture part of the screen

1. Click **Screenshot** on the bar. If it’s missing, [add the widget](bar.md).
2. When the screen dims, drag a box around the area you want. Release the mouse button to capture it.
3. If the box stays on screen, drag its edges to adjust it and press **Enter**. Press **Esc** to cancel.
4. Click the notification to open the saved picture, or paste it into a message.

For a keyboard shortcut, choose an action under **Screenshots** in **Settings → Input & Shortcuts → Keyboard shortcuts**. The picture follows your settings in **Desktop → Screenshots**. Choose **Capture a region and annotate** or **Capture a display and annotate** to open the editor every time.

With **Confirm region** on, press **Ctrl+C** to copy or **Ctrl+S** to save. **Enter** uses your usual destinations. **Space** does too unless you use it as the modifier. To send the selection directly, even with the editor on, set [`skip_annotate_on_copy_save`](reference/pollen/activity.md#shell.screenshot.skip_annotate_on_copy_save) in your configuration file. These shortcuts leave any configured pipe command in place.

Under **Settings → Desktop → Screenshots → Capture area**, choose **Move and resize modifier** if you want to draw a new box even inside the previous one. Hold that key and left-drag to move the box. Right-drag with the key held in an outer third of the box to resize an edge or corner.

These settings also apply to Umbriel’s own `screenshot-region`, `screenshot-output`, `screenshot-window` and `screenshot-all` actions while Pollen Desktop is running. Umbriel uses its own `[screenshot]` settings when it isn’t. An action with `--pipe` always goes straight to your command.

Turn on `remember_last_region` in [Screenshots](reference/pollen/activity.md#shell-screenshot) to start with your last selection, even after pressing **Esc**. With no modifier configured, drag inside the box to move it or drag an edge to resize it.

Screen capture requires Umbriel with `umbriel-screen-capture-v1`. You can still open an existing image with **Annotate** in the file manager’s **Open With** menu, or with `pollen-msg annotate <path>`, without capture support.

## Choose a screen

Right-click **Screenshot** and choose **Fullscreen**. If you have more than one display, click anywhere on the screen you want to capture.

To include all your screens in one image, start a region capture and press **Ctrl + A**, or run `pollen-msg screenshot-all`. `pollen-msg screenshot-output` captures the active display. Add a display name to choose another, or `--pick` to click one.

## Pick a color

Run `pollen-msg color-pick` to freeze the screen. The magnifier shows the pixel’s hex and RGB values. Scroll to zoom in or out. Move the pointer to a color and use the arrow keys to adjust by one pixel. Hold **Shift** to move ten pixels. Click or press **Enter** to copy the hex value. Press **Esc** to cancel.

## Mark up a picture before sharing

Turn on **Annotate before delivering** in **Settings → Desktop → Screenshots**. After you take a screenshot, make your changes and choose **Done**. Screenshots of the lock screen skip the editor. To start over, press **Ctrl + R** and select a new area.

Run `pollen-msg screenshot-annotate` to freeze every display at its own resolution. To draw over the live desktop, run `pollen-msg annotate` and press **Z** when you want to freeze it. **Ctrl + W** captures the window that had focus when the editor opened.

You can change the **Output directory** in **Settings → Desktop → Screenshots**. If pasting a capture doesn’t work, check that copying is enabled there and that [clipboard history](clipboard.md) is on.

## Record your screen

Install `gpu-screen-recorder` 5 or 6 so Pollen can find it on your `PATH`. Recording uses PipeWire and Umbriel’s screen sharing portal.

Use the **Recorder** tile in Control Center or [add the Screen recorder widget](bar.md#add-or-move-a-widget) to a bar. If you customized Home, you can [add Recorder](controls.md#customize-home) to your layout. Both show the elapsed recording time and a pause icon when paused.

1. Click the tile or widget, or run `pollen-msg recording-start`.
2. Choose a screen, window or region in the share picker and select **Share**. Press **Esc** to cancel.
3. Right-click either control to pause and right-click again to resume. From a terminal, use `pollen-msg recording-pause` and `pollen-msg recording-resume`.
4. Click either control or run `pollen-msg recording-stop` to save the video.

![The share picker with tabs for screens, windows and a region. One screen is selected.](assets/portal-share-picker.webp)

Apps that share your screen, such as video calls, open the same picker. You can [choose a preferred screen](reference/portal/README.md#screencast.default_monitor) without starting a share automatically. Press **Space** to select a card and **Enter** to share. If the app allows several sources, you can select cards across tabs.

Click the saved recording notification or its **Open** button to play the video in your default player. Use **Show in folder** to find the file in your file manager. These actions also work for [instant replay clips](#save-an-instant-replay).

By default, Pollen saves MP4 files in **Recordings** inside your Videos folder. It records H.264 video at up to 60 FPS with the pointer and desktop audio. The microphone stays off.

Open **Settings → Desktop → Screen Recording** to choose a folder, file format, frame rate and whether to include the pointer. Changes apply the next time you start a recording, even if the share picker is still open.

Choose **MKV** under **File format** to use VP8. If you switch to **MP4** with VP8 selected, Pollen uses H.264. Switching back to MKV restores VP8.

Turn on **Record microphone** to choose an input for screen recordings. **System default** follows your current microphone. **Record desktop audio** captures the default output. Turn both on to mix them into one track or both off for a silent video.

If a selected microphone shows **Unavailable**, reconnect it, choose another input or turn off **Record microphone** before starting.

Expand **Screen Recording** for [video and audio encoding settings](reference/pollen/activity.md#shell-recording). CPU encoding uses H.264. Switching back to GPU restores your selected video codec. Choose **Constant** for video editors that require a fixed frame rate.

Under **Saved videos**, turn on **Copy to clipboard** to paste each saved recording or replay clip as a file. **Recording filename** and **Replay filename** accept separate patterns such as `Talk %Y-%m-%d %H-%M-%S`. Leave out the folder and extension. Pollen adds a number if the name is taken. Leave either pattern blank to use the default.

In **Settings → Input & Shortcuts → Keyboard shortcuts**, choose an action under **Screencasting**, such as **Start or stop screen recording** or **Pause or resume screen recording**. For [handwritten shortcuts](reference/umbriel/shortcuts.md#keybinds), use `spawn pollen-msg recording-toggle` and `spawn pollen-msg recording-pause-toggle`.

To keep the bar clear when idle, turn on **Hide when inactive** in either widget’s settings. Start recording or replay from Control Center or a shortcut to bring that widget back.

Run `pollen-msg recording-status` to check the current state, elapsed recording time, last saved path and any error. The state stays `starting` while the picker is open.

## Save an instant replay

Instant replay keeps the most recent part of your screen capture so you can save a clip after something happens. It starts only when you turn it on. Stop a regular recording before starting replay.

1. Add **Replay** to [Control Center](controls.md#customize-home) or **Instant replay** to [a bar](bar.md#add-or-move-a-widget).
2. Click the replay control and choose what to share. The square stop button appears beside it.
3. Click **Save clip** or the save icon on the bar. You can save more clips while replay keeps running.
4. Click the square to stop. This discards the unsaved buffer and keeps the clips you saved.

In **Settings → Desktop → Screen Recording**, set **Replay length** to between 5 seconds and 1 hour. The default is 30 seconds in RAM. Longer clips use more memory. Clips use your recording folder, file format, sound and video settings. A clip can be shorter while the buffer fills or slightly longer to start on a video keyframe.

Choose **Start or stop instant replay** and **Save replay clip** under **Screencasting** in the shortcut editor. The equivalent commands are `pollen-msg replay-toggle` and `pollen-msg replay-save`. You can also use `pollen-msg replay-start` and `pollen-msg replay-stop` separately. These commands work without a tile or widget. While buffering, `pollen-msg recording-status` reports `replaying` and the timer stops counting at the selected length.
