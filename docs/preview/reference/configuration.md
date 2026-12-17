---
section: Umbriel reference
config: umbriel
order: 1
icon: settings
label: Files and startup
---

# Umbriel configuration

Write your settings in `~/.config/umbriel/config.toml`. Umbriel then reads `~/.config/umbriel/settings.toml`, where Settings saves changes. Values from Settings take priority. For a panel, the bar or the dock, use [Pollen’s file](README.md) instead.

## Check your changes

Run `umbriel config validate` to check for mistakes. A valid change usually takes effect when you save the file. If a change fails, Umbriel keeps its last working settings. Check the file and line shown in the error message.

## `[include]`

Use `files` to split your configuration into smaller files. A relative path starts in the folder containing the current file. Use `[include.optional]` for files that may be missing.

## `[general]`

For older X11 applications, look for the keys starting with `xwayland`. Changes to startup commands apply at the next login.

| Key | What it controls |
| --- | --- |
| `attach_modal_dialogs` | Attach a modal dialog to its parent, so it follows the parent and holds its input. |
| `autostart` | Commands started once with the session. Changes require a restart. |
| `focus_on_activate` | Let application activation requests focus and reveal their target. |
| `honor_restored_maximize` | Honor maximize requests an application makes while its window opens, until it acknowledges its opening layout. |
| `mod_key` | Modifier represented by `Mod` in keybinds. |
| `nvidia_sync_workaround` | Wait for GPU completion on composed NVIDIA outputs without explicit synchronization. Applies on reload. |
| `show_cheatsheet` | Show the keybind cheatsheet when Umbriel starts. |
| `xwayland` | Start Xwayland lazily for X11 applications. Changes require a restart. |
| `xwayland_native_resolution` | Show outputs to X11 applications at their physical resolution, so they render sharp on scaled outputs. Changes require a restart. |
| `xwayland_primary_output` | Connector or monitor identity to publish as the X11 primary monitor. Applies on reload. Empty leaves primary selection unmanaged. |
| `xwayland_xsettings` | Announce the interface scale and cursor theme to X11 applications through XSETTINGS. Turn it off to run your own XSETTINGS manager, such as `xsettingsd`. Changes require a restart. |

## `[drm]`

| Key | What it controls |
| --- | --- |
| `ignored_devices` | Absolute card or render-node paths. Prefer stable `/dev/dri/by-path` links. |
| `ignored_pci_addresses` | PCI addresses in `domain:bus:slot.function` form. |

## `[environment]`

Each entry sets an environment variable for programs started by Umbriel.

## `[events]`

Set `lid_close` and `lid_open` to commands that run when you close or open a laptop lid. For actions after inactivity, see [idle timers](session.md#idle).

## `[screencast]`

| Key | What it controls |
| --- | --- |
| `disable_dynamic_confirmation` | Apply set and follow actions immediately without first confirming them. This can expose another window or output after an accidental key press. |

## `[global_shortcuts."<app-id>"]`

Application shortcuts are separate from [your global bindings](shortcuts.md). A binding you set in the default key map takes priority.
