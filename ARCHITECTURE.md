# Architecture

How Pollen's parts fit together: processes, ownership and boundaries (IPC, D-Bus, Wayland protocols, files, config keys, packages). It does not describe classes or functions. A change to a boundary updates this file in the same commit.

## Packages

Every package is built from one source release at one version. Programs that are useful on their own get their own package; the rest ship together behind the `pollen` meta package.

| Package | Contents | Depends on |
| --- | --- | --- |
| `pollen-toolkit` | `libpollen-toolkit.so`, private, in `/usr/lib/pollen/`; the toolkit's icon font, translations and icons | none from Pollen |
| `umbriel` | Compositor, default configuration | wlroots 0.20; optional: Xwayland, libsystemd, dinit |
| `xdg-desktop-portal-umbriel` | Portal: screen sharing, screenshots, global shortcuts, input capture, picker | `umbriel`, xdg-desktop-portal, PipeWire; for the picker: `pollen-toolkit (= version)` |
| `pollen-desktop` | Desktop UI (panels, launcher, notifications), Luau plugin runtime, `pollen-polkit`, `pollen-theme` | `pollen-toolkit (= version)`, `umbriel` |
| `pollen-greeter` | Display manager and lock screen, PAM helper, polkit policy | `pollen-toolkit (= version)`, `umbriel`, greetd, PAM |
| `pollen-settings` | Settings app, onboarding | `pollen-toolkit (= version)`, `pollen-desktop` |
| `pollen-printers` | Printer management (CUPS front end) | `pollen-toolkit (= version)`, CUPS |
| `luciole` | File manager | `pollen-toolkit (= version)` |
| `lumen` | Mount daemon and its tray item | `pollen-toolkit (= version)`, udisks2 |
| `pinentry-pollen` | Pinentry, if it lands | `pollen-toolkit (= version)` |
| `pollen-session` | Session entry (`wayland-sessions/*.desktop`), start script, portal configuration, systemd and dinit units | `umbriel`, `pollen-desktop`, `xdg-desktop-portal-umbriel` |
| `pollen` | Meta package | `pollen-session`, `pollen-greeter`, `pollen-settings`; recommends `pollen-printers`, `luciole`, `lumen`, `pollen-wallpapers` |

## Decisions

### Processes

- Settings is a separate application, not part of the `pollen-desktop` process.
- The lock screen runs in the greeter process, merged with the display manager. Login and unlock are the same screen, so they share one implementation.
- The greeter runs on Umbriel, not on a compositor of its own, so the move from the login screen to the desktop is seamless.
- The polkit agent is its own process, `pollen-polkit`. A password prompt stays apart from `pollen-desktop` and its plugins, and a crash in one does not take down the other.
- Theme colors are computed by `pollen-theme`, a run-once program shipped in `pollen-desktop`.

### Ownership

- The compositor owns hot corners and hot edges. It sees pointer input directly, and they keep working without `pollen-desktop`.
- The compositor owns the overview. Umbriel has the most complete one, and Umbriel must stay usable without `pollen-desktop`.
- `umbriel` and `luciole` keep their own configuration folders and files, so each one works without the rest of Pollen.
- Umbriel reads `config.toml`, written by hand, then `settings.toml`, written only by the Settings app. It reads `settings.toml` automatically, without an include, and its values win. No program edits a file written by hand.
- `pollen-desktop` and the greeter keep Noctalia's file layout under the `pollen` name: `~/.config/pollen/` for files written by hand, `~/.local/state/pollen/` for settings and state written by programs, and `/var/lib/pollen-greeter/` for the greeter's system-wide files.
- Generated theme files: built-in templates write `pollen-theme.<ext>` in the place the app reads themes from, such as its config folder or `~/.local/share/color-schemes/`, so they never touch a file written by hand, and never edit an app's own config; where an app needs it, the user includes or selects the theme once, as the docs show. User and community templates write to the path they declare, which may be a name the app requires; before turning one on, the user sees its path, or the command that computes the path, and any script it runs. Nothing from a template runs until it is turned on.
- Umbriel and Luciole read `pollen-theme.toml` from their own config folder automatically, and work without it. Colors written by hand win over it: in Umbriel those set in `config.toml`, in Luciole those in `colors.toml`.
- `pollen-desktop` holds every idle timing in the user session, including when to lock. The greeter's lock keeps none of its own.

### Communication

- Programs talk to Umbriel's control socket through one client in `protocols/umbriel-ipc/`, next to the socket's command and event names, built into each program that uses it. Umbriel's own command-line tool uses it too, and the toolkit stays free of Umbriel.
- Every command and event on Umbriel's socket is public and documented, along with the command-line form where one exists. New ones can be added at any time; a renamed or removed one keeps working for one release, and the versioned feeds change by adding a version.
- A Wayland protocol file used by two programs lives once in `protocols/wayland/`. The portal's copies of Umbriel's protocol files move there.
- `protocols/` is used only at build time. Nothing from it is installed, so moving files there changes nothing for people running Umbriel outside Pollen.

### Session lifecycle

- Init system units ship as inert files in `pollen-session`, never as a dependency. Pollen builds and runs without systemd.
- The greeter supports greetd only. One login manager to integrate and test.
- Shutdown and reboot go through `systemctl`, then `loginctl`, with no privilege-helper fallbacks.

### Failure behavior

- The portal restarts after a lost connection to Umbriel rather than reconnecting.
- Apps started by Umbriel stop when it crashes, so nothing keeps running without a screen.

### Packages and naming

- The toolkit starts from `noctalia-shell/lib`, the most complete version; changes in the other projects' versions are not merged in.
- The icon font is built from the `noctalia-dev/tabler-icons` fork and committed in `toolkit/assets/fonts/`. Distribution builds are offline, and the font must match the icon names the toolkit uses.
- The toolkit is one private shared object, not linked statically into each program. One copy in memory, and one package to update for a fix.
- `libpollen-toolkit.so` is private (no headers, no stable ABI, outside the linker path) and every package pins its exact version. Distribution library policy does not apply, and all packages come from the same release.
- Xwayland is an optional dependency. Pollen builds and runs without XWayland.
- `umbriel` and `luciole` keep their names. They are known on their own and stay usable outside Pollen.
- The desktop UI's package and binary are `pollen-desktop`, built from `desktop/`. "Shell" is not used: `pollen-shell` would read as a rename of noctalia-shell, and the word is taken by shell toolkits; the desktop UI has no user-facing brand of its own.
- The project maintains packages for Arch and Nix. Other distributions (Fedora, Debian, Gentoo, Guix, openSUSE, Void) are packaged by their communities, as they already are for the source projects.
- The repository's flake ships the packages and the NixOS, Home Manager and hjem modules. Umbriel, noctalia-shell, noctalia-greeter and Luciole already maintain these in their own repositories.
- Onboarding ships in `pollen-settings`. It sets a subset of the same settings.
- Printer management is its own package, recommended by `pollen`. Users who do not print can leave it out.
- `lumen` uses udisks2 for now. Its backend can be swapped without changing the package split.
- Pinentry ships as `pinentry-pollen`. GnuPG's own variants (`pinentry-gnome3`, `pinentry-qt`, `pinentry-curses`) and third-party ones (`pinentry-rofi`, `pinentry-bemenu`) all use `pinentry-<name>`, and distributions select one through alternatives.
