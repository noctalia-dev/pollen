# Pollen

A lightweight desktop environment built from Umbriel, Noctalia and the Noctalia greeter, reworked into one cohesive desktop.

The project is in its specification phase. Start with [specs/README.md](specs/README.md).

## Layout

| Path | Contents |
| --- | --- |
| `specs/` | Binding specifications: what Pollen is and how its parts fit together |
| `lib/` | Shared library used by every component |
| `compositor/` | Wayland compositor |
| `shell/` | Desktop shell |
| `greeter/` | Login screen |
| `session/` | Session entry, systemd units, portal configuration |
| `protocols/` | Protocols shared between components |
| `third_party/` | Vendored dependencies |
| `packaging/` | Distribution packages |
| `tests/` | Tests that span components |
| `docs/` | User documentation, rendered by the website |
| `brand/` | Logo and colors |
| `website/` | Websites |

The code directories are empty until the specs are settled.
