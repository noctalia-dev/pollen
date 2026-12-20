# Architecture

How Pollen's parts fit together: processes, ownership and boundaries (IPC, D-Bus, Wayland protocols, files, config keys, packages). It does not describe classes or functions. A change to a boundary updates this file in the same commit.

## Packages

Every package is built from one source release at one version. Programs that are useful on their own get their own package; the rest ship together behind the `pollen` meta package.

| Package | Contents | Depends on |
| --- | --- | --- |
| `pollen-toolkit` | `libpollen-toolkit.so`, private, in `/usr/lib/pollen/`; the toolkit's icon font, translations and icons | none from Pollen |
| `umbriel` | Compositor, default configuration | `pollen-toolkit (= version)`, wlroots 0.20; optional: Xwayland, libsystemd, dinit |
| `xdg-desktop-portal-umbriel` | Portal: screen sharing, screenshots, global shortcuts, input capture, picker | `umbriel`, xdg-desktop-portal, PipeWire; for the picker: `pollen-toolkit (= version)` |
| `pollen-desktop` | Desktop UI (panels, launcher, notifications), Luau plugin runtime, `pollen-polkit`, `pollen-theme`, `pollen-msg`; the launcher calculator's private `libpollen-calc.so` in `/usr/lib/pollen-desktop/` | `pollen-toolkit (= version)`, `umbriel` |
| `pollen-greeter` | Display manager and lock screen, PAM helper, polkit policy | `pollen-toolkit (= version)`, `umbriel`, greetd, PAM |
| `pollen-settings` | Settings app, onboarding | `pollen-toolkit (= version)`, `pollen-desktop` |
| `pollen-printers` | Printer management (CUPS front end) | `pollen-toolkit (= version)`, CUPS |
| `luciole` | File manager, `luciole-drives` | `pollen-toolkit (= version)`, GVfs, UDisks2 |
| `pinentry-pollen` | Pinentry, if it lands | `pollen-toolkit (= version)` |
| `pollen-session` | Session entry (`wayland-sessions/*.desktop`), start script, portal configuration, systemd and dinit units | `umbriel`, `pollen-desktop`, `xdg-desktop-portal-umbriel` |
| `pollen` | Meta package | `pollen-session`, `pollen-greeter`, `pollen-settings`; recommends `pollen-printers`, `luciole`, `pollen-wallpapers` |

## Decisions

### Processes

- Settings is a separate application, not part of the `pollen-desktop` process.
- The lock screen runs in the greeter process, merged with the display manager. Login and unlock are the same screen, so they share one implementation. The greeter never loads plugins, in login or lock mode, so no plugin code runs next to a password field.
- The greeter runs on Umbriel, not on a compositor of its own. At login, greetd starts Umbriel under the `greeter` account, and that Umbriel launches only `pollen-greeter` in login mode.
- When the screen locks, the user's running Umbriel starts `pollen-greeter` in lock mode as that user. The idle timer and the session menu ask for a lock over Umbriel's socket; Umbriel handles the lock shortcut itself, so locking works even if `pollen-desktop` has crashed. Umbriel ignores a second lock request while locked.
- `pollen-session` starts `pollen-desktop` and `pollen-polkit` once Umbriel is ready and has published the session environment: as user services under systemd; under dinit or without a service manager, through the session launcher inside the login session.
- D-Bus starts the portal, Luciole and `luciole-drives` on demand. D-Bus alone does not start `luciole-drives` when a drive is plugged in, so `pollen-desktop` sends it a first request at startup when drive integration is on.
- `luciole-drives` is a small daemon that watches, mounts, unmounts and safely removes drives. It ships in `luciole` and shares its drive code, which goes through GIO and GVfs, with UDisks2 behind them; Luciole browses drives and unlocks encrypted volumes, and works without Pollen. `pollen-desktop` shows the bar widget, drive menu and notifications, and keeps GVfs and UDisks2 out of its own dependencies.
- Drives are not mounted automatically by default. Notifications cover a new drive, a safe removal and errors; startup and ordinary changes stay quiet.
- The polkit agent is its own process, `pollen-polkit`. A password prompt stays apart from `pollen-desktop` and its plugins, and a crash in one does not take down the other.
- `pollen-theme`, a run-once program shipped in `pollen-desktop`, computes colors for every palette source, renders templates and runs their hooks. `pollen-desktop` requests both light and dark colors as JSON, selects the mode and animates transitions.

### Ownership

- The compositor owns hot corners and hot edges. It sees pointer input directly, and they keep working without `pollen-desktop`.
- The compositor owns the overview. Umbriel has the most complete one, and Umbriel must stay usable without `pollen-desktop`.
- `umbriel` and `luciole` keep their own configuration folders and files, so each one works without the rest of Pollen.
- Each configurable daemon (`umbriel`, `pollen-desktop`) owns its own configuration resolution, validation, reloading and override persistence. `pollen-settings` is a client over each daemon's IPC: it reads the resolved base and override state and sends batch set/unset mutations, never parsing handwritten configs or writing override files directly. Tables merge by key; arrays replace as a unit. Resetting a setting removes its override so the underlying value takes effect again.
- Umbriel resolves handwritten `~/.config/umbriel/config.toml` and its includes, and takes an opt-in `--overrides <path>` file layered last. `pollen-session` passes `$XDG_STATE_HOME/pollen/umbriel.toml`, keeping standalone Umbriel independent of Pollen. Settings reads `config-dump` and enables persistent edits through `config-overrides` only when Umbriel reports an overrides path. The `outputs` query supplies monitor identities, live geometry and supported modes. CLI `umbriel config set` stays ephemeral by default. Removing or moving an inherited keybind writes `"unbind"` for the original chord.
- `pollen-desktop` and the greeter keep immutable handwritten files in `~/.config/pollen/` and program state in `$XDG_STATE_HOME/pollen/` (usually `~/.local/state/pollen/`). Desktop GUI overrides live in `$XDG_STATE_HOME/pollen/pollen.toml`, validated and written by `pollen-desktop` over IPC. The greeter keeps system-wide files in `/var/lib/pollen-greeter/`.
- Desktop services such as networking and Bluetooth stay active independently of Control Center so closing a view does not interrupt a connection.
- The desktop uses one theme configuration across wallpapers. Choosing a picture changes the palette only when the wallpaper is the palette source.
- Built-in palettes ship with `pollen-theme` in `pollen-desktop`. `pollen-settings` stores none and lists them through `pollen-desktop`'s IPC, and draws itself with the palette `pollen-desktop` is showing (`theme-palette`), falling back to the bundled Pollen palette when the desktop is unreachable.
- Pollen writes GTK settings (GSettings, `settings.ini`) to theme apps and never reads them. Fonts, text size and the icon theme come from Pollen's own configuration (`[shell] font_family`, `font_size`, `icon_theme`); an empty font family means fontconfig's `sans-serif`.
- Generated theme files: built-in templates write `pollen-theme.<ext>` in the place the app reads themes from, such as its config folder or `~/.local/share/color-schemes/`, so they never touch a file written by hand, and never edit an app's own config; where an app needs it, the user includes or selects the theme once, as the docs show. User and community templates write to the path they declare, which may be a name the app requires; before turning one on, the user sees its path, or the command that computes the path, and any script it runs. Nothing from a template runs until it is turned on.
- Umbriel and Luciole read `pollen-theme.toml` from their own config folder automatically, and work without it. Colors written by hand win over it: in Umbriel those set in `config.toml`, in Luciole those in `colors.toml`.
- The widget editor in `pollen-desktop` also edits the lock screen's layout, including where the login box sits, saved in the user's own settings like the desktop's. The login box is the only element always shown; the clock and everything else are ordinary built-in widgets, placed by a default layout the user can change. The layout is data only: the greeter draws the login box and built-in widgets itself. In login and lock mode alike, if the saved login box position points to a missing display or falls off-screen, the greeter shows its default login box instead.
- The login screen copies the last user's look and lock screen layout, login box included, when that is turned on in the Settings app. The copy goes into `/var/lib/pollen-greeter/`, with lower priority than the administrator's configuration.
- `pollen-desktop` holds every idle timing in the user session, including when to lock. The greeter's lock keeps none of its own.

### Communication

- Programs talk to Umbriel's control socket through one client in `protocols/umbriel-ipc/`, next to the socket's command and event names, built into each program that uses it. Umbriel's own command-line tool uses it too, and the toolkit stays free of Umbriel.
- Programs talk to `pollen-desktop` through `protocols/pollen-desktop-ipc/` over `$POLLEN_DESKTOP_SOCKET` or `$XDG_RUNTIME_DIR/pollen-desktop-$WAYLAND_DISPLAY.sock`. Both desktop and Umbriel clients use newline-framed JSON. `pollen-msg` sends `cmd`, a string array `args` and the caller's `cwd` so quoting and relative paths survive the trip. Replies carry `ok` (a JSON value, `null` for no output) or `err` (a message). The same socket offers `config-dump`, `config-overrides` (structured `set`, `unset`, `unset_all`), `config-reload`, `palettes`, `templates` and `theme-palette` (the shell palette being shown: `light` and a `colors` map of every color role). `config-set` persists through the same validation and save path as Settings. Streaming dmenu uses `pollen-desktop-dmenu-$WAYLAND_DISPLAY.sock`.
- `{"cmd":"subscribe"}` keeps the desktop socket open after `{"ok":null}`. Subsequent lines carry `{"event":"config-changed"}` or `{"event":"palette-changed","palette":…}` with the `theme-palette` result. Clients refresh their snapshot on connection and reconnect after a disconnect. Slow readers can be disconnected.
- Settings queries `windows` and `layers` when a rule editor opens so users can choose an application ID or layer namespace from the running session.
- Settings sends display edits and resets together through `output-preview`. Umbriel owns the rollback timer and returns a preview ID and timeout. Settings uses that ID with `output-confirm` to save or `output-revert` to cancel. Umbriel restores the previous layout on timeout even if Settings exits.
- Every command and event on Umbriel's socket is public and documented, along with the command-line form where one exists. New ones can be added at any time; a renamed or removed one keeps working for one release, and the versioned feeds change by adding a version.
- Settings and the desktop share the toolkit client for `org.freedesktop.portal.FileChooser` on the session bus so the session chooses the file and folder picker.
- Settings sends desktop notifications through `org.freedesktop.Notifications` on the session bus. The desktop provides this service.
- `pollen-desktop` requires `umbriel-screen-capture-v1` for screen capture. Umbriel selects regions and displays, samples colors, captures windows and freezes all outputs together at their native resolutions. Only the requester receives the result. The desktop remembers the region and handles annotation and delivery. Umbriel's own screenshot actions use its standalone settings.
- `pollen-desktop` sends no startup usage reports. Plugin votes use a separate token for each plugin so they need no shared installation identifier.
- A Wayland protocol file used by two programs lives once in `protocols/wayland/`. The portal's copies of Umbriel's protocol files move there.
- `protocols/` is used only at build time. Nothing from it is installed, so moving files there changes nothing for people running Umbriel outside Pollen.

### Session lifecycle

- Init system units ship as inert files in `pollen-session`, never as a dependency. Pollen builds and runs without systemd.
- The greeter supports greetd only. One login manager to integrate and test.
- Each login starts a fresh Umbriel as the user. Once greetd accepts the login, the greeter's Umbriel fades every display to a plain background and exits with the greeter; greetd then runs Pollen's session entry, which calls `start-umbriel` under systemd, dinit or neither. The new Umbriel draws the same background first, on the same virtual terminal, and keeps display modes where possible, so the handover stays smooth; a mode change can still blank the screen briefly.
- Logout sends Umbriel `session-quit`, stops the session services, and greetd brings back the greeter.
- Shutdown and reboot go through `systemctl`, then `loginctl`, with no privilege-helper fallbacks. If both fail, the error is shown and the session stays open.

### Failure behavior

- The portal restarts after a lost connection to Umbriel rather than reconnecting.
- When Umbriel crashes, the session ends, the apps it started stop, and greetd returns to the login screen.
- Umbriel restarts the lock screen if it crashes while locked, so recovery works without `pollen-desktop`. Every screen stays covered and apps get no input until unlock. It retries at once, backs off after repeated crashes, and then offers a manual retry.
- `pollen-session` restarts `pollen-desktop` and `pollen-polkit` independently of each other, the same way it starts them. A restart waits for the same readiness, retries are limited, and retrying stops when the session ends. If the desktop keeps crashing, the user can still restart it or log out through Umbriel; the user can retry an interrupted authentication request.
- The portal restarts independently, with a retry limit.
- After a crash, each program restores its last successful save. Passwords and pending prompts are discarded, and active screen shares end.

### Packages and naming

- The toolkit starts from `noctalia-shell/lib`, the most complete version; changes in the other projects' versions are not merged in.
- The toolkit owns desktop entry matching, application icon lookup and image decoding. When Umbriel joins this tree, it will use these alongside wlroots and keep working without the desktop process.
- The icon font is built from the `noctalia-dev/tabler-icons` fork and committed in `toolkit/assets/fonts/`. Distribution builds are offline, and the font must match the icon names the toolkit uses.
- The toolkit is one private shared object, not linked statically into each program. One copy in memory, and one package to update for a fix.
- The toolkit installs its data, such as the icon font, in `<datadir>/pollen-toolkit/`. `POLLEN_TOOLKIT_ASSETS_DIR` points elsewhere for development and tests; programs do not copy it into their own data.
- `libpollen-toolkit.so` is private (no headers, no stable ABI, outside the linker path) and every package pins its exact version. Distribution library policy does not apply, and all packages come from the same release.
- The launcher calculator's libqalculate side is a private module, `libpollen-calc.so`, that `pollen-desktop` loads on the first calculation and unloads when the launcher closes, so a session that is not calculating does not carry libqalculate in memory. It lives in `/usr/lib/pollen-desktop/`, which is in `pollen-desktop`'s run path, because the toolkit's directory may belong to a separately installed package.
- Xwayland is an optional dependency. Pollen builds and runs without XWayland.
- `umbriel` and `luciole` keep their names. They are known on their own and stay usable outside Pollen.
- The desktop UI's package and binary are `pollen-desktop`, built from `desktop/`. "Shell" is not used: `pollen-shell` would read as a rename of noctalia-shell, and the word is taken by shell toolkits; the desktop UI has no user-facing brand of its own.
- The project maintains packages for Arch and Nix. Other distributions (Fedora, Debian, Gentoo, Guix, openSUSE, Void) are packaged by their communities, as they already are for the source projects.
- The repository's flake ships the packages and the NixOS, Home Manager and hjem modules. Umbriel, noctalia-shell, noctalia-greeter and Luciole already maintain these in their own repositories.
- Onboarding ships in `pollen-settings`. It sets a subset of the same settings.
- Printer management is its own package, recommended by `pollen`. Users who do not print can leave it out.
- Pinentry ships as `pinentry-pollen`. GnuPG's own variants (`pinentry-gnome3`, `pinentry-qt`, `pinentry-curses`) and third-party ones (`pinentry-rofi`, `pinentry-bemenu`) all use `pinentry-<name>`, and distributions select one through alternatives.
