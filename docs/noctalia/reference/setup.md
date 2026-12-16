---
section: Reference
order: 12
icon: settings
label: Installation and startup
---

# Install and start Noctalia

If you can already see Noctalia’s bar, go to the [desktop tour](../tour.md). These instructions are for setting up Noctalia separately on a Wayland desktop.

## Choose a package

Follow the [installation instructions for your distribution](https://docs.noctalia.dev/noctalia/getting-started/installation/) or the [NixOS guide](https://docs.noctalia.dev/noctalia/getting-started/nixos/). To remove an existing installation, follow the [uninstall guide](https://docs.noctalia.dev/noctalia/getting-started/uninstall/) for the method you used.

## Start with Umbriel

If your session doesn’t already start Noctalia, add `"noctalia"` to the existing `autostart` list under `[general]` in `~/.config/umbriel/config.toml`. Keep any other entries. With no existing startup commands, the section looks like this.

```toml
[general]
autostart = ["noctalia"]
```

This takes effect at the next login. Use one startup method to avoid launching the desktop twice.

## Shortcuts for the whole desktop

To enable the [window switcher](../windows.md#switch-without-using-the-mouse) on **Alt + Tab**, add these lines to Umbriel’s `[keybinds]` table. Check for existing bindings on the same keys first.

```toml
"Alt+Tab" = "spawn noctalia msg window-switcher hold"
"Alt+Shift+Tab" = "spawn noctalia msg window-switcher hold reverse"
```

See [Umbriel keybindings](../../umbriel/keybinds.md) for other actions and [Noctalia commands](https://docs.noctalia.dev/noctalia/ipc/) for the panels and controls you can open.

## Other setups

- [Hyprland](https://docs.noctalia.dev/noctalia/compositor-settings/hyprland/)
- [KDE Plasma](https://docs.noctalia.dev/noctalia/compositor-settings/kde/)
- [Labwc](https://docs.noctalia.dev/noctalia/compositor-settings/labwc/)
- [MangoWC](https://docs.noctalia.dev/noctalia/compositor-settings/mango/)
- [Niri](https://docs.noctalia.dev/noctalia/compositor-settings/niri/)
- [Sway and Scroll](https://docs.noctalia.dev/noctalia/compositor-settings/sway-scroll/)
- [Start as a user service](https://docs.noctalia.dev/noctalia/compositor-settings/systemd-service/)

If calendar sign-in or clipboard history stops working between logins, check that your [keyring](https://docs.noctalia.dev/noctalia/configuration/secret-service/) starts and unlocks with the session.
