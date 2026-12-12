# Packages

Every package is built from one source release at one version. Programs that are useful on their own get their own package; the rest ship together behind the `pollen` meta package.


| Package | Contents | Depends on |
| --- | --- | --- |
| `pollen-libs` | `libpollen.so`, private, in `/usr/lib/pollen/`; the library's fonts, translations and icons | none from Pollen |
| `umbriel` | Compositor, default configuration | wlroots 0.20; optional: Xwayland, libsystemd, dinit |
| `xdg-desktop-portal-umbriel` | Portal: screen sharing, screenshots, global shortcuts, input capture, picker | `pollen-libs (= version)`, `umbriel`, xdg-desktop-portal, PipeWire |
| `pollen-desktop` | Shell, Luau plugin runtime, polkit agent | `pollen-libs (= version)`, `umbriel` |
| `pollen-greeter` | Display manager and lock screen, PAM helper, polkit policy | `pollen-libs (= version)`, greetd, PAM |
| `pollen-settings` | Settings app, onboarding | `pollen-libs (= version)`, `pollen-desktop` |
| `pollen-printers` | Printer management (CUPS front end) | `pollen-libs (= version)`, CUPS |
| `luciole` | File manager | `pollen-libs (= version)` |
| `lumen` | Mount daemon and its tray item | `pollen-libs (= version)`, udisks2 |
| `pinentry-pollen` | Pinentry, if it lands | `pollen-libs (= version)` |
| `pollen-session` | Session entry (`wayland-sessions/*.desktop`), start script, portal configuration, systemd and dinit units | `umbriel`, `pollen-desktop`, `xdg-desktop-portal-umbriel` |
| `pollen` | Meta package | `pollen-session`, `pollen-greeter`, `pollen-settings`; recommends `pollen-printers`, `luciole`, `lumen`, `pollen-wallpapers` |

## Decisions

- The shared library is one private shared object, not linked statically into each program. One copy in memory, and one package to update for a fix.
- `libpollen.so` is private (no headers, no stable ABI, outside the linker path) and every package pins its exact version. Distribution library policy does not apply, and all packages come from the same release.
- Init system units ship as inert files in `pollen-session`, never as a dependency. Pollen builds and runs without systemd.
- Xwayland is an optional dependency. Pollen builds and runs without XWayland.
- `umbriel` and `luciole` keep their names. They are known on their own and stay usable outside Pollen.
- The shell's package and binary are `pollen-desktop`. Pollen's shell grows out of noctalia-shell, and `pollen-shell` would read as a rename of it; the shell has no user-facing brand of its own.
- The greeter supports greetd only. One login manager to integrate and test.
- The repository's flake ships the packages and the NixOS, Home Manager and hjem modules. Umbriel, noctalia-shell, noctalia-greeter and Luciole already maintain these in their own repositories.
- Onboarding ships in `pollen-settings`. It sets a subset of the same settings.
- Printer management is its own package, recommended by `pollen`. Users who do not print can leave it out.
- `lumen` uses udisks2 for now. Its backend can be swapped without changing the package split.
- Pinentry ships as `pinentry-pollen`. GnuPG's own variants (`pinentry-gnome3`, `pinentry-qt`, `pinentry-curses`) and third-party ones (`pinentry-rofi`, `pinentry-bemenu`) all use `pinentry-<name>`, and distributions select one through alternatives.
