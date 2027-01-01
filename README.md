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

Pollen has no release yet. To build the development version, follow the guide for your distribution:

- [Arch Linux](docs/install-arch.md), with the `pollen-git` package
- [NixOS](docs/install-nixos.md), with the flake
- [Other distributions](docs/install-source.md), with `just install`

## Start Pollen

Log out and choose **Pollen** on the login screen, or run `pollen-session` from a TTY. If you already use Umbriel with another shell, [change a few settings first](docs/first-login.md#coming-from-noctalia-or-umbriel).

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
