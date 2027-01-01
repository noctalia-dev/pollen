---
section: Install
order: 4
icon: monitor
label: First login
references:
  Umbriel autostart: reference/umbriel/README.md#general
  Keyboard shortcuts: reference/umbriel/shortcuts.md#keybinds
---

# Log in for the first time

Once Pollen is installed, log out and choose **Pollen** on the login screen. Without a login screen, run `pollen-session` from a text console.

New to Pollen? [Take the tour](tour.md).

## Coming from Noctalia or Umbriel

Pollen has its own panels, launcher and notifications, so it takes the place of Noctalia or any other shell. It reads your existing Umbriel configuration. Before you log in:

1. Back up `~/.config/umbriel`.
2. Remove `noctalia` or your other shell from `autostart` in your Umbriel configuration. Otherwise both run at once.
3. Change shortcuts that run `noctalia msg` to their [`pollen-msg` equivalents](reference/pollen/commands.md). For the launcher, that’s `pollen-msg panel-toggle launcher`.

Noctalia settings don’t carry over.

To go back, restore your backup and choose **Umbriel** on the login screen.

## If Pollen doesn’t start

Choose **Umbriel** or another session to log in. Then look at the messages from your last attempt:

```sh
journalctl --user -b -u umbriel@pollen.service -u pollen-desktop.service
```

If the desktop starts but the bar or panels stop responding, see [Restart the desktop](recovery.md). For anything else, ask in [Help & Support](https://github.com/noctalia-dev/pollen/discussions/categories/help-support).
