# Pollen

A lightweight desktop environment: the Umbriel compositor, the Luciole file manager, the desktop UI and the greeter, built as one cohesive desktop.

Start with [SCOPE.md](SCOPE.md), then [ARCHITECTURE.md](ARCHITECTURE.md) and [CONTRIBUTING.md](CONTRIBUTING.md).
`toolkit/`, `settings/`, `desktop/` and `greeter/` are under active development; the remaining components land one at a time.

## Install from source

Run `just install` from the repository root to build and install the release version of the enabled components. Meson installs under `/usr/local` by default. See [Build](CONTRIBUTING.md#build) for other build modes and staging.

With the PAM development files installed, the build includes [Greeter](greeter/README.md). Locking requires a matching Umbriel build. Installing Greeter does not change your login manager.

## Start Pollen

Pollen does not have its own login session yet. Until `pollen-session` arrives, run it from the Umbriel session:

1. [Install Umbriel](https://docs.noctalia.dev/umbriel/installation/). Pollen follows its development version, `umbriel-git`.
2. As your own user, create `~/.config/systemd/user/umbriel.service.d/pollen.conf`:

   ```ini
   [Service]
   ExecStart=
   ExecStart=umbriel --overrides %S/pollen/umbriel.toml -s pollen-desktop
   ```

   This starts the desktop with Umbriel and lets Settings save compositor changes. Keep `%S` as written: systemd replaces it with your state directory, but does not expand `~`. If `umbriel` is not in `/usr/bin` or `/usr/local/bin`, use its full path.
3. Run `systemctl --user daemon-reload`, log out and choose **Umbriel** on the login screen.
4. Umbriel's default configuration binds Super to the Noctalia launcher. To open Pollen's launcher instead, open **Keyboard shortcuts** in Settings and change that shortcut to run `pollen-msg panel-toggle launcher`.

If your Umbriel configuration already starts `noctalia` or `pollen-desktop` from `autostart`, remove that entry.

Without systemd, run this from a TTY:

```sh
start-umbriel --overrides "${XDG_STATE_HOME:-$HOME/.local/state}/pollen/umbriel.toml" -s pollen-desktop
```

To return to plain Umbriel, delete `pollen.conf` and run `systemctl --user daemon-reload` again.

## Layout

| Path | Package | Contents |
| --- | --- | --- |
| `toolkit/` | `pollen-toolkit` | Shared graphics toolkit for Pollen's own programs |
| `umbriel/` | `umbriel` | Umbriel, the Wayland compositor |
| `desktop/` | `pollen-desktop` | Panels, launcher, notifications and the rest of the desktop UI |
| `greeter/` | `pollen-greeter` | Login and lock screen |
| `luciole/` | `luciole` | Luciole, the file manager |
| `settings/` | `pollen-settings` | The Settings app and onboarding |
| `session/` | `pollen-session` | Session entry, systemd units, portal configuration |
| `protocols/` | | Protocols shared between components |
| `third_party/` | | Vendored dependencies |
| `packaging/` | | Distribution packages |
| `tests/` | | Tests that span components |
| `docs/` | | User documentation, rendered by the website |
| `brand/` | | Logo and colors |
| `website/` | | pollendesktop.com: home page, blog, releases and docs |

Packages listed in [ARCHITECTURE.md](ARCHITECTURE.md#packages) without a directory here get one when their code arrives.
