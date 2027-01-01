---
section: Umbriel
config: umbriel
order: 1
icon: settings
label: Configuration
---

# Umbriel configuration

Write your Umbriel settings in `~/.config/umbriel/config.toml`. For panels, bars and their widgets, use [Pollen’s file](../pollen/README.md) instead.

In a Pollen session, Umbriel loads `$XDG_STATE_HOME/pollen/umbriel.toml` (usually `~/.local/state/pollen/umbriel.toml`) on top of `config.toml` via `--overrides`. Standalone Umbriel ignores this file unless `--overrides` is passed. Settings talks to Umbriel over IPC to read your resolved configuration and persist changes into that override file without touching `config.toml`.

If **Keyboard shortcuts**, **Window rules** or another Umbriel page asks you to enable editing, choose **Pollen** at your next login. To enable editing in a standalone session, use this command when starting Umbriel.

```sh
umbriel --overrides "${XDG_STATE_HOME:-$HOME/.local/state}/pollen/umbriel.toml"
```

Settings shows saved values. Temporary changes made with `umbriel config set` take priority in the running session and stay out of the overrides file.

Tables merge key by key, while ordered lists such as `[[window_rule]]` and `[[layer_rule]]` replace the base list as a whole when overridden. Multiple rules can match the same window, so their order matters.

Most changes save automatically. In the [window rule editor](rules.md#windowrule), choose **Save rule**. On **Displays**, choose **Keep changes** to save the preview. The reset arrow beside a page name removes the overrides for that page and leaves your entries in `config.toml` intact.

## Check your changes

Run `umbriel config validate` to check your handwritten configuration. Umbriel usually applies valid changes when you save the file. If a change fails, Umbriel keeps its last working settings. Check the file and line shown in the error message.

## `[include]`

Use `files` to split your configuration into smaller files. A relative path starts in the folder containing the current file. Use `[include.optional]` for files that may be missing.

## `[general]`

For older X11 applications, look for the keys starting with `xwayland`. Changes to startup commands apply at the next login.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `attach_modal_dialogs` | bool | `true` | Attach a modal dialog to its parent, so it follows the parent and holds its input. |
| `autostart` | string array | `[]` | Shell commands started in list order at sign-in. [Startup & Session](../../settings.md#start-applications-at-sign-in) saves installed apps as `gio launch` commands. |
| `focus_on_activate` | bool | `false` | Let application activation requests focus and reveal their target. |
| `honor_restored_maximize` | bool | `false` | Honor maximize requests an application makes while its window opens, until it acknowledges its opening layout. |
| `lock_output` | string | `""` | Display connector or monitor identity for initial keyboard focus when locking. An empty or unavailable choice uses the first active display. |
| `mod_key` | enum |  | Modifier represented by `Mod` in keybinds: `Super`, `Alt`, `Ctrl` or `Shift`. |
| `nvidia_sync_workaround` | bool | `true` | Wait for GPU completion on composed NVIDIA outputs without explicit synchronization. Applies on reload. |
| `show_cheatsheet` | bool | `true` | Show the keybind cheatsheet when Umbriel starts. |
| `xwayland` | bool | `true` | Start Xwayland lazily for X11 applications. Changes require a restart. |
| `xwayland_native_resolution` | bool | `false` | Show outputs to X11 applications at their physical resolution, so they render sharp on scaled outputs. Changes require a restart. |
| `xwayland_primary_output` | string | `""` | Connector or monitor identity to publish as the X11 primary monitor. Applies on reload. Empty leaves primary selection unmanaged. |
| `xwayland_xsettings` | bool | `true` | Announce the interface scale and cursor theme to X11 applications through XSETTINGS. Turn it off to run your own XSETTINGS manager, such as `xsettingsd`. Changes require a restart. |

## `[drm]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `ignored_devices` | string array |  | Absolute card or render-node paths. Prefer stable `/dev/dri/by-path` links. |
| `ignored_pci_addresses` | string array |  | PCI addresses in `domain:bus:slot.function` form. |

## `[environment]`

Each entry sets an environment variable for programs started by Umbriel. In a Pollen session, apps activated through D-Bus also receive these settings, except for bus addresses, the runtime directory and the dinit socket. Log out and back in to apply changes.

## `[events]`

Set `lid_close` and `lid_open` to commands that run when you close or open a laptop lid. For actions after inactivity, see [idle timers](../pollen/session.md#idle).

## `[screencast]`

This setting controls [actions that change a running share](actions.md#screencasting). Set the preferred screen and frame rate in the [portal’s file](../portal/README.md#screencast).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `disable_dynamic_confirmation` | bool | `false` | Apply set and follow actions immediately without first confirming them. This can expose another window or output after an accidental key press. |

## `[global_shortcuts."<app-id>"]`

Application shortcuts are separate from [your global bindings](shortcuts.md). A binding you set in the default key map takes priority.

Use the exact application and shortcut IDs from `umbriel global-shortcuts --json`. For example, to assign one shortcut and disable another:

```toml
[global_shortcuts."org.example.App"]
"push-to-talk" = "Mod+Shift+M"
"toggle-overlay" = ""
```

These entries override the graphical editor and the app’s preferred keys. Remove an entry to restore the remembered preference. New shortcut IDs still need [your approval](../portal/README.md#global-shortcut-approval).

Use a single keyboard chord, not a modifier alone, mouse button, wheel event or sequence. Only an explicit override can assign a printable key with no modifier or just Shift. **Ctrl+Alt+Esc** and virtual terminal switching shortcuts stay reserved. Otherwise the first app to register a chord gets it.

## `[screenshot]`

Umbriel uses these settings for its own [screenshot actions](actions.md#screenshots) when Pollen Desktop isn’t running. While it is, they follow [Pollen Desktop’s settings](../pollen/activity.md#shell-screenshot).

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `confirm_region` | bool | `true` | Wait for confirmation after you select a region. |
| `copy_to_clipboard` | bool | `true` | Copy each screenshot. |
| `freeze_screen` | bool | `true` | Freeze the picture while you select a region. |
| `path` | string | `"~/Pictures/Screenshots/%Y-%m-%d_%H-%M-%S.png"` | Where to save files. Date codes such as `%Y` are filled in. |
| `region_border_width` | float | `2.0` | Width of the selection outline, from 0 to 20. |
| `region_dim_opacity` | float | `0.52` | How dark the area outside the selection gets, from 0 to 1. |
| `region_modifier` | enum | `"none"` | Key that moves or resizes the selection while held: `none`, `super`, `ctrl`, `alt`, `shift` or `space`. |
| `save_to_file` | bool | `true` | Save each screenshot to `path`. |
| `show_region_dimensions` | bool | `true` | Show the size of the selection. |
| `show_region_hint` | bool | `true` | Show the keyboard help while selecting. |
