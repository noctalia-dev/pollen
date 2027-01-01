---
section: Getting started
order: 8
label: Umbriel
icon: layout
---

# Umbriel

Umbriel is a Wayland compositor. You can run it on its own or with another shell. You don’t need Pollen Desktop.

## Start a session

Install the `umbriel` package, then choose **Umbriel** at login. With the default bindings, **Super + Return** opens Kitty if it’s installed and **Super + Esc** asks you to confirm logout.

## Set up your workspace

Edit `~/.config/umbriel/config.toml`. For example, to start new workspaces with freely movable windows, set `mode` in the `[layout]` table:

```toml
[layout]
mode = "stacking"
```

Run `umbriel config validate` to check the file. Umbriel applies most changes when you save. A standalone session ignores changes saved by Pollen Settings unless you explicitly [enable overrides](reference/umbriel/README.md).

- [Compare window layouts](reference/umbriel/layouts.md)
- [Set keyboard shortcuts](reference/umbriel/shortcuts.md#keybinds) and [look up actions](reference/umbriel/actions.md)
- [Start a shell or other apps at login](reference/umbriel/README.md#general)
- [Control Umbriel from a script](reference/umbriel/ipc.md)

## Older release

[Umbriel v1.1.0 manual](https://github.com/noctalia-dev/umbriel/blob/v1.1.0/docs/user/index.md)
