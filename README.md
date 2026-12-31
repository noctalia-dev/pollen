# Pollen

A lightweight desktop environment: the Umbriel compositor, the Luciole file manager, the desktop UI and the greeter, built as one cohesive desktop.

Start with [SCOPE.md](SCOPE.md), then [ARCHITECTURE.md](ARCHITECTURE.md) and [CONTRIBUTING.md](CONTRIBUTING.md).
See [MAINTAINERS.md](MAINTAINERS.md) for trusted release signing keys.
`toolkit/`, `settings/`, `desktop/`, `session/`, `greeter/`, `luciole/`, `calculator/` and `pinentry/` are under active development; the remaining components land one at a time.

## Install from source

Run `just install` from the repository root to build and install the release version of the enabled components. Meson installs under `/usr/local` by default. See [Build](CONTRIBUTING.md#build) for other build modes and staging.

To skip Calculator, Pinentry or both, configure the release build first. Use one flag for each app you want to skip.

```sh
just configure release -Dcalculator=disabled -Dpinentry=disabled
just install
```

Meson remembers these choices for `just build release` and `just install`. To restore the defaults, run `just configure release -Dcalculator=auto -Dpinentry=auto`.

Desktop requires the Polkit development files. With the PAM development files installed, the build includes Greeter for screen locking and leaves your login manager unchanged. To use Pollen’s sign-in screen at boot, follow the [Greeter installation guide](greeter/README.md#installation).

With the libassuan and libgpg-error development files installed, Meson also builds Pollen’s optional [GnuPG passphrase prompt](docs/session.md#respond-to-gnupg-prompts). Installing it leaves your GnuPG configuration untouched.

## Start Pollen

1. [Install Umbriel](https://docs.noctalia.dev/umbriel/installation/) with `start-umbriel-desktop` and the matching `xdg-desktop-portal-umbriel` backend. Pollen follows the development version, `umbriel-git`.
2. Install Pollen as above.
3. Log out and choose **Pollen** on the login screen, or run `pollen-session` from a TTY.

The [Pollen session](session/README.md) starts Desktop and its authentication agent. Settings saves compositor changes for each account. You don’t need to edit a systemd unit.

**Switching from the manual setup?** Your saved shortcuts and other overrides still apply. Remove any `pollen-desktop` or competing shell entry from Umbriel’s `autostart` before signing in. The old `~/.config/systemd/user/umbriel.service.d/pollen.conf` only affects **Umbriel**. To restore standalone Umbriel, remove that workaround and run `systemctl --user daemon-reload`.

## Layout

| Path | Package | Contents |
| --- | --- | --- |
| `toolkit/` | `pollen-toolkit` | Shared graphics toolkit for Pollen's own programs |
| `umbriel/` | `umbriel` | Umbriel, the Wayland compositor |
| `desktop/` | `pollen-desktop` | Panels, launcher, notifications and the rest of the desktop UI |
| `greeter/` | `pollen-greeter` | Login and lock screen |
| `calculator/` | `pollen-calc` | Calculator |
| `pinentry/` | `pinentry-pollen` | Optional GnuPG passphrase prompt |
| `luciole/` | `luciole` | Luciole, the file manager |
| `settings/` | `pollen-settings` | The Settings app and onboarding |
| `session/` | `pollen-session` | Session entry, launcher, systemd and dinit services, portal configuration |
| `protocols/` | | Protocols shared between components |
| `third_party/` | | Vendored dependencies |
| `packaging/` | | Distribution packages, see [PACKAGING.md](PACKAGING.md) |
| `tests/` | | How to run the tests, which live in each component |
| `docs/` | | User documentation, rendered by the website |
| `brand/` | | Logo and colors |
| `website/` | | pollendesktop.com: home page, blog, releases and docs |

Packages listed in [ARCHITECTURE.md](ARCHITECTURE.md#packages) without a directory here get one when their code arrives.
