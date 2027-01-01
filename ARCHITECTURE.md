# Architecture

Pollen runs as separate programs. Each owns its state and exposes what other programs need through a public interface.

## Packages

Every package is built from one source release at one version. Programs that are useful on their own get their own package; the rest ship together behind the `pollen` meta package.

| Package | Contents | Depends on |
| --- | --- | --- |
| `pollen-toolkit` | `libpollen-toolkit.so`, private, in `/usr/lib/pollen/`; the toolkit's icon font | none from Pollen |
| `umbriel` | Compositor, private `umbriel-app-icon` helper, default configuration | `pollen-toolkit (= version)`, `xdg-desktop-portal-umbriel`, wlroots 0.20; optional: Xwayland, libsystemd, dinit |
| `xdg-desktop-portal-umbriel` | Portal: screen sharing, screenshots, global shortcuts, input capture, clipboard, inhibition, picker and shortcuts editor | xdg-desktop-portal, PipeWire; for the picker: `pollen-toolkit (= version)` |
| `pollen-desktop` | Desktop UI (panels, launcher, notifications), Luau plugin runtime, `pollen-polkit`, `pollen-theme`, `pollen-msg`, private `pollen-desktop-recovery` helper and the launcher calculator's private `libpollen-calc.so` in `/usr/lib/pollen-desktop/` | `pollen-toolkit (= version)`, `umbriel` |
| `pollen-greeter` | Login and lock screen, optional `pollen-login` manager, PAM helper, `pollen-login-appearance`, polkit policy | `pollen-toolkit (= version)`, `umbriel`, PAM |
| `pollen-settings` | Settings app, onboarding | `pollen-toolkit (= version)`, `pollen-desktop` |
| `pollen-printers` | Printer management (CUPS front end) | `pollen-toolkit (= version)`, CUPS |
| `pollen-calc` | Standalone calculator | `pollen-toolkit (= version)`, libqalculate |
| `luciole` | File manager | `pollen-toolkit (= version)`, GVfs, UDisks2 |
| `pinentry-pollen` | Wayland passphrase prompt for GnuPG | `pollen-toolkit (= version)`, libassuan, libgpg-error |
| `pollen-session` | Session entry (`wayland-sessions/*.desktop`), start script, portal configuration, systemd and dinit units | `umbriel`, `pollen-desktop`, `xdg-desktop-portal-umbriel` |
| `pollen` | Meta package | `pollen-session`, `pollen-greeter`, `pollen-settings`; recommends `pollen-printers`, `luciole`, `pollen-wallpapers` |

`pollen-toolkit` is one private shared library with no stable ABI. Its consumers pin the exact release and use its assets in place. The toolkit depends on no Pollen program.

The project maintains Arch and Nix packages. Other distributions package Pollen independently.

## Session and authentication

- At login, `pollen-login` starts Umbriel under the greeter account. That compositor runs only `pollen-greeter`, which talks directly to the login manager over a private socket. Locking uses the same greeter on the user's already running compositor.
- `pollen-session` starts `pollen-desktop` and `pollen-polkit` once Umbriel is ready and restarts them independently. The session works with systemd, dinit or neither.
- Umbriel owns the session lock and the lock shortcut. The desktop can request a lock but cannot unlock the session. If the greeter crashes, Umbriel keeps every output covered, blocks input and restarts the greeter.
- Neither the greeter nor the polkit agent loads plugins. Password prompts stay outside the desktop process.
- A compositor crash ends the session. Logout returns to the display manager. D-Bus activates the portal and Luciole on demand.

## Ownership

- Umbriel owns input, hot corners, the overview, the window switcher and display configuration. It must work without `pollen-desktop`.
- Umbriel uses window-provided pixels directly. For themed application icons it requests pixels from its `umbriel-app-icon` helper, so an icon file cannot stall or crash the compositor. The helper asks `pollen-desktop` for the icon theme, and uses the toolkit's fallback themes when the desktop is not running.
- `pollen-desktop` chooses which bar a panel joins and owns contents, placement and focus requests. Umbriel draws the requested backgrounds, borders and shadows through `umbriel-shell-material-v1`. Joining a panel to a bar does not merge their input surfaces.
- `pollen-desktop` owns idle timers, including when to request a lock. Its services run independently of the views that control them.
- Umbriel selects and captures screen content through `umbriel-screen-capture-v1`. Only the requester receives the result. While the desktop is running, it also receives the captures started by Umbriel's own screenshot actions, except those piped to a command. The desktop handles annotation and delivery.
- `xdg-desktop-portal-umbriel` handles applications' portal requests for screen sharing, screenshots, global shortcuts, input capture and session inhibition. Clipboard sharing requires separate approval from a compositor that supports it. It owns the share picker and the PipeWire streams, and captures from Umbriel over Wayland. Umbriel owns approval and enforcement for global shortcuts and input capture.
- The desktop edits the lock screen layout as data. The greeter renders it with built-in widgets only. User preferences cannot override the administrator's login settings.
- The system bus activates `pollen-login-appearance` on demand. It owns the shared login appearance. Settings requests administrator approval through the service to choose one account or stop sharing. Desktop and Settings can publish updates from that account’s active local session.
- Luciole owns drive monitoring, mounting and safe removal. It also works outside Pollen.
- `pollen-theme` computes colors and renders templates on demand. The desktop owns the active palette and publishes it to Settings.
- Built-in templates write dedicated theme files. The GTK templates also add an import to the user's `gtk.css` while enabled. Handwritten colors in Umbriel and Luciole take precedence. Before enabling a user or community template, users must see its output path or the command that computes it, and any scripts it runs. Nothing runs before opt-in.

## Configuration and communication

- Umbriel and `pollen-desktop` each resolve, validate and reload their own configuration. Settings and onboarding are clients. They query and change settings over IPC, never by editing files.
- GUI changes are persistent overrides, separate from handwritten config. Resetting an override reveals the underlying value. `pollen-session` opts Umbriel into this layer so standalone sessions stay independent.
- Umbriel owns display previews and rolls back unconfirmed changes even if Settings exits.
- Each control socket has one client shared by all callers, including command-line tools: [Umbriel IPC](protocols/umbriel-ipc/) and [desktop IPC](protocols/pollen-desktop-ipc/). Umbriel's socket is public. Renamed or removed commands remain compatible for one release.
- Wayland protocols used by multiple programs belong in [protocols/wayland/](protocols/wayland/). Protocol definitions are build inputs, not runtime dependencies.
- Settings and the desktop use the file chooser portal. The desktop provides `org.freedesktop.Notifications` on the session bus and publishes the Qt color scheme through the Settings portal. GTK handles the other portal settings.
- The desktop sends no startup usage reports. Plugin votes use per-plugin tokens, not a shared installation identifier.
