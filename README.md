<p align="center">
  <a href="https://pollendesktop.com"><img src="brand/logo/pollen-mark.svg" alt="Pollen" width="160" /></a>
</p>

<h1 align="center">Pollen</h1>

<p align="center">
  <strong>A Linux desktop that's easy to learn and yours to shape</strong>
</p>

<p align="center">
  Pollen is a Wayland desktop that feels familiar from the first login. Start with a desktop that works out of the box, then make it your own with custom panels, themes, widgets and plugins.
</p>

<p align="center">
  <a href="https://pollendesktop.com">
    <img src="https://img.shields.io/badge/website-FD9900?style=for-the-badge&labelColor=FD9900&logo=firefoxbrowser&logoColor=1B1B1B" alt="Website" />
  </a>
  <a href="https://pollendesktop.com/docs/">
    <img src="https://img.shields.io/badge/docs-FD9900?style=for-the-badge&labelColor=FD9900&logo=gitbook&logoColor=1B1B1B" alt="Docs" />
  </a>
  <a href="https://discord.noctalia.dev/">
    <img src="https://img.shields.io/badge/discord-FD9900?style=for-the-badge&labelColor=FD9900&logo=discord&logoColor=1B1B1B" alt="Discord" />
  </a>
  <a href="https://www.reddit.com/r/pollendesktop/">
    <img src="https://img.shields.io/badge/reddit-FD9900?style=for-the-badge&labelColor=FD9900&logo=reddit&logoColor=1B1B1B" alt="Reddit" />
  </a>
</p>

<p align="center">
  <img src="docs/assets/desktop-control-center.webp" alt="The Pollen desktop with Control Center open, showing the clock, weather, music, quick toggles and sliders." width="860" />
</p>

Pollen is made of the [Umbriel](umbriel/) compositor, the [Luciole](luciole/) file manager, the [desktop UI](desktop/) and the [login and lock screen](greeter/). Umbriel and Luciole also work on their own.

- **Use it:** [install from source](#install-from-source), then [start Pollen](#start-pollen) and take the [tour](https://pollendesktop.com/docs/tour/).
- **Work on it:** start with [SCOPE.md](SCOPE.md), then [ARCHITECTURE.md](ARCHITECTURE.md) and [CONTRIBUTING.md](CONTRIBUTING.md).
- **Verify a release:** see [MAINTAINERS.md](MAINTAINERS.md) for trusted signing keys.

## Install from source

On Arch Linux and its derivatives, build and install a package with every component and its dependencies:

```sh
git clone https://github.com/noctalia-dev/pollen.git
cd pollen/packaging/arch
makepkg -si
```

It replaces the separate `umbriel`, `luciole` and `xdg-desktop-portal-umbriel` packages. To update, run `git pull` and `makepkg -si` again. If you used `just install` before, first run `sudo ninja -C build-release uninstall` from the repository root. Programs left in `/usr/local` would run instead of the packaged ones.

On other distributions, install the [build dependencies](PACKAGING.md#build-dependencies), then run `just install` from the repository root to build and install the release version of the enabled components. Meson installs under `/usr/local` by default. See [Build](CONTRIBUTING.md#build) for other build modes and staging.

To skip Calculator, Pinentry or both, configure the release build first. Use one flag for each app you want to skip.

```sh
just configure release -Dcalculator=disabled -Dpinentry=disabled
just install
```

Meson remembers these choices for `just build release` and `just install`. To restore the defaults, run `just configure release -Dcalculator=auto -Dpinentry=auto`.

Desktop requires the Polkit development files. With the PAM development files installed, the build includes Greeter for screen locking and leaves your login manager unchanged. To use Pollen’s sign-in screen at boot, follow the [Greeter installation guide](greeter/README.md#installation). The Arch package [only needs two commands](greeter/README.md#arch-linux).

With the libassuan and libgpg-error development files installed, Meson also builds Pollen’s optional [GnuPG passphrase prompt](docs/session.md#respond-to-gnupg-prompts). Installing it leaves your GnuPG configuration untouched.

## Start Pollen

1. Build the compositor and portal together with the desktop. See [Packaging](PACKAGING.md#umbriel-and-its-portal) for dependencies.
2. Install Pollen as above. Avoid mixing standalone and Pollen builds of the same program.
3. Log out and choose **Pollen** on the login screen, or run `pollen-session` from a TTY.

The [Pollen session](session/README.md) starts Desktop and its authentication agent. Settings saves compositor changes for each account. You don’t need to edit a systemd unit.

**Switching from the manual setup?** Your saved shortcuts and other overrides still apply. Remove any `pollen-desktop` or competing shell entry from Umbriel’s `autostart` before signing in. The old `~/.config/systemd/user/umbriel.service.d/pollen.conf` only affects **Umbriel**. To restore standalone Umbriel, remove that workaround and run `systemctl --user daemon-reload`.

## Layout

| Path | Package | Contents |
| --- | --- | --- |
| `toolkit/` | `pollen-toolkit` | Shared graphics toolkit for Pollen's own programs |
| `umbriel/` | `umbriel` | Umbriel, the Wayland compositor |
| `portal/` | `xdg-desktop-portal-umbriel` | Screen sharing, screenshots, shortcuts, input capture and session inhibition |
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

## License

Pollen is licensed under the [MIT License](LICENSE). Third-party components and assets retain their own licenses and notices.
