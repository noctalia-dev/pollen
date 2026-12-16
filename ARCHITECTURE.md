# Architecture

How Pollen's parts fit together: processes, ownership and boundaries (IPC, D-Bus, Wayland protocols, files, config keys, packages). It does not describe classes or functions. A change to a boundary updates this file in the same commit.

## Processes

## Ownership

Which process owns each piece of state and configuration.

## Communication

IPC, D-Bus and Wayland protocols between components.

## Session lifecycle

Login, startup, logout, shutdown.

## Failure behavior

What happens when each process crashes or restarts.

## Packages

Every package is built from one source release at one version. Programs that are useful on their own get their own package; the rest ship together behind the `pollen` meta package.

| Package | Contents | Depends on |
| --- | --- | --- |
| `pollen-toolkit` | `libpollen-toolkit.so`, private, in `/usr/lib/pollen/`; the toolkit's icon font, translations and icons | none from Pollen |
| `umbriel` | Compositor, default configuration | wlroots 0.20; optional: Xwayland, libsystemd, dinit |
| `xdg-desktop-portal-umbriel` | Portal: screen sharing, screenshots, global shortcuts, input capture, picker | `pollen-toolkit (= version)`, `umbriel`, xdg-desktop-portal, PipeWire |
| `pollen-desktop` | Desktop UI (panels, launcher, notifications), Luau plugin runtime, polkit agent | `pollen-toolkit (= version)`, `umbriel` |
| `pollen-greeter` | Display manager and lock screen, PAM helper, polkit policy | `pollen-toolkit (= version)`, `umbriel`, greetd, PAM |
| `pollen-settings` | Settings app, onboarding | `pollen-toolkit (= version)`, `pollen-desktop` |
| `pollen-printers` | Printer management (CUPS front end) | `pollen-toolkit (= version)`, CUPS |
| `luciole` | File manager | `pollen-toolkit (= version)` |
| `lumen` | Mount daemon and its tray item | `pollen-toolkit (= version)`, udisks2 |
| `pinentry-pollen` | Pinentry, if it lands | `pollen-toolkit (= version)` |
| `pollen-session` | Session entry (`wayland-sessions/*.desktop`), start script, portal configuration, systemd and dinit units | `umbriel`, `pollen-desktop`, `xdg-desktop-portal-umbriel` |
| `pollen` | Meta package | `pollen-session`, `pollen-greeter`, `pollen-settings`; recommends `pollen-printers`, `luciole`, `lumen`, `pollen-wallpapers` |

## Decisions

- The compositor owns hot corners and hot edges. It sees pointer input directly, and they keep working without `pollen-desktop`.
- The compositor owns the overview. Umbriel has the most complete one, and Umbriel must stay usable without `pollen-desktop`.
- Settings is a separate application, not part of the `pollen-desktop` process.
- The lock screen runs in the greeter process, merged with the display manager. Login and unlock are the same screen, so they share one implementation.
- The greeter runs on Umbriel, not on a compositor of its own, so the move from the login screen to the desktop is seamless.
- The toolkit starts from `noctalia-shell/lib`, the most complete version; changes in the other projects' versions are not merged in.
- The icon font is built from the `noctalia-dev/tabler-icons` fork and committed in `toolkit/assets/fonts/`. Distribution builds are offline, and the font must match the icon names the toolkit uses.
- The toolkit is one private shared object, not linked statically into each program. One copy in memory, and one package to update for a fix.
- `libpollen-toolkit.so` is private (no headers, no stable ABI, outside the linker path) and every package pins its exact version. Distribution library policy does not apply, and all packages come from the same release.
- Init system units ship as inert files in `pollen-session`, never as a dependency. Pollen builds and runs without systemd.
- Xwayland is an optional dependency. Pollen builds and runs without XWayland.
- `umbriel` and `luciole` keep their names. They are known on their own and stay usable outside Pollen.
- `umbriel` and `luciole` keep their own configuration folders and files, so each one works without the rest of Pollen.
- Umbriel reads `config.toml`, written by hand, then `settings.toml`, written only by the Settings app. It reads `settings.toml` automatically, without an include, and its values win. No program edits a file written by hand.
- The desktop UI's package and binary are `pollen-desktop`, built from `desktop/`. "Shell" is not used: `pollen-shell` would read as a rename of noctalia-shell, and the word is taken by shell toolkits; the desktop UI has no user-facing brand of its own.
- The greeter supports greetd only. One login manager to integrate and test.
- The project maintains packages for Arch and Nix. Other distributions (Fedora, Debian, Gentoo, Guix, openSUSE, Void) are packaged by their communities, as they already are for the source projects.
- The repository's flake ships the packages and the NixOS, Home Manager and hjem modules. Umbriel, noctalia-shell, noctalia-greeter and Luciole already maintain these in their own repositories.
- Onboarding ships in `pollen-settings`. It sets a subset of the same settings.
- Printer management is its own package, recommended by `pollen`. Users who do not print can leave it out.
- `lumen` uses udisks2 for now. Its backend can be swapped without changing the package split.
- Pinentry ships as `pinentry-pollen`. GnuPG's own variants (`pinentry-gnome3`, `pinentry-qt`, `pinentry-curses`) and third-party ones (`pinentry-rofi`, `pinentry-bemenu`) all use `pinentry-<name>`, and distributions select one through alternatives.
