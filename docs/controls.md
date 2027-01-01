---
section: Getting started
order: 3
icon: adjustments
label: Control Center
references:
  Control Center: reference/pollen/panels.md#controlcenter
---

# Change a setting from Control Center

Click the Control Center button on the bar or right-click an empty part of the bar or the screen frame. On **Home**, use the sun slider to [adjust screen brightness](display.md). Use the speaker and microphone sliders to change their levels. Click either audio icon to mute it.

![Control Center with the clock, weather and music on the left, and tiles and sliders on the right.](assets/desktop-control-center.webp)

Click the arrow at the end of an audio slider to [switch speakers or headphones](sound.md). Hover over the current track or use **Tab** to reveal the playback controls.

## Customize Home

Open **Settings → Bars & Panels → Control Center**. Choose **Add control** beside **Left** or **Right** and search for a control to add at the bottom of that column. Drag controls to reorder them or move them between columns. Click a control or use its **Control actions** button to move or remove it without dragging. Removing a control from Home doesn’t turn off the feature.

A card takes a whole row. Two tiles next to each other share a row. Put a card between them to give each tile a row of its own. Each column scrolls separately. Empty one column for a narrower Home. If you remove everything, click **Customize Home** to start again.

[Enable a plugin](plugins.md) to add its controls to the same picker. If you disable the plugin, Home hides its controls but remembers where you put them.

## Use the tiles

Click a tile’s icon or name to turn the feature on or off. Click the arrow beside it to open more controls without changing its state. You can also reach the arrow with **Tab** and press **Enter**.

- **Wi-Fi** shows the connected network. Use its arrow to [choose another network](network.md).
- **Bluetooth** shows a connected device. Use its arrow to [connect a device](bluetooth.md).
- **DND** toggles Do Not Disturb. Use its arrow to [read notifications](notifications.md).
- **Recorder** starts or stops a [screen recording](screenshots.md#record-your-screen). Right-click to pause or resume. The timer excludes paused time.
- **Replay** starts [instant replay](screenshots.md#save-an-instant-replay). Click **Save clip** to keep the last few moments. The square button stops buffering.

Click **Night Light** to toggle its schedule. Right-click it to switch in or out of **Always On** mode. **Caffeine** keeps the computer awake until you switch it off.

Click the clock or its background to [change the wallpaper](wallpaper.md). Click the calendar card to open the calendar. The system readings and current track also open their own views.

Click the battery percentage to open [Power](power.md). If your computer has no battery, Home shows the connected device with the least charge. The row disappears when no device reports a battery.

Use the back arrow or your mouse’s **Back** and **Forward** buttons to revisit views. Right-click an empty part of the bar to return to **Home**. If you’re already on **Home**, right-clicking there closes Control Center. You can also press **Esc** or click outside the panel to close it.

You can hide the tile labels, the session controls or the border around your picture under [`[control_center]`](reference/pollen/panels.md#controlcenter) in your configuration file.

## Find a tab quickly

Open the launcher, type **/pan** and start typing the tab name. For example, search for **calendar** to open your [events](calendar.md) directly. While Control Center is open, **Ctrl + Tab** moves to the next tab.

## Check what the computer is doing

On **Home**, **Up** shows how many hours and minutes your computer has been running. Click the row with CPU, RAM and GPU usage to open **System**. If the graphs are empty, check that `enabled` isn’t `false` under [`[system.monitor]`](reference/pollen/devices.md#system-monitor) in your configuration file.
