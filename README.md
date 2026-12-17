# Pollen

A lightweight desktop environment: the Umbriel compositor and the Luciole file manager, with Noctalia and its greeter reworked around them into one cohesive desktop.

The project is in its design phase. Start with [SCOPE.md](SCOPE.md), then [ARCHITECTURE.md](ARCHITECTURE.md) and [CONTRIBUTING.md](CONTRIBUTING.md).
Code arrives one component at a time once the architecture settles its boundaries, starting with `toolkit/`.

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
| `website/` | | One SvelteKit project, one static build per site |

Packages listed in [ARCHITECTURE.md](ARCHITECTURE.md#packages) without a directory here get one when their code arrives.
