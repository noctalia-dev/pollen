---
section: Everyday tasks
order: 6
icon: shield
label: Privacy
references:
  Offline mode: reference/pollen/shell.md#shell.offline_mode
---

# Choose what the desktop remembers

You can limit online features and decide which histories to keep.

## Limit online features

Turn on **Offline mode** under **Settings → Power & Security → Privacy & Permissions**. This stops the desktop from fetching weather reports, community palettes and album covers. Your browser and other apps can still connect to the internet.

To hide the place name while keeping the forecast, see [Weather and location](weather.md).

## Review app permissions

Some apps ask before they can share your keyboard or react to a shortcut. Pollen can’t verify the app name in these prompts, so only approve a request you were expecting.

### Let an app use your keyboard or pointer

This lets an app send your typing and pointer to another computer. Press **Enter** on your keyboard to allow it once. If you see the option, press **R** to remember your choice. Press any other key or click to refuse.

If your keyboard or pointer seems stuck in the app, press **Ctrl + Alt + Esc** on a physical keyboard to take it back. Locking the screen also stops sharing.

### Let an app use a shortcut

An app can ask for a shortcut that works while you’re in another window, such as push-to-talk. Check the keys on each page and press **Enter** to continue. **Enter** on the last page approves and remembers them. Any other key or a click cancels.

### Take back access

Run these in a terminal to remove everything you’ve approved. Apps have to ask again.

```sh
umbriel input-capture-revoke all
umbriel global-shortcuts-revoke all
```

To remove just one app, see [input sharing](reference/portal/README.md#input-capture) or [app shortcuts](reference/portal/README.md#global-shortcut-approval).

## Review other histories

- [Clipboard history](clipboard.md) can contain both pictures and text. Check the pinned entries when clearing it.
- [Notification history](notifications.md) can keep messages after a pop-up disappears. You can limit how long they stay.
- [Calendar accounts](calendar.md) bring events into Control Center. Google sign-in and token refresh use Pollen’s service at `api.pollendesktop.com`. Offline mode pauses online calendar updates, not local calendars.
