# Pollen Settings

A native, interactive design prototype for the unified Pollen desktop
environment. It uses the same C++23, Wayland, EGL/OpenGL ES and Noctalia UI
toolkit as the other desktop components.

**This is just a mockup for now**

## Run

On NixOS:

```sh
cd pollen-settings
nix develop path:.
just configure
just build
just run
```

Use `just run --page panels`, `just run --page shortcuts`, or
`./build-debug/pollen-settings --help` for direct access to a page.

Build the installable package with `nix build path:.` or run it without
installing with `nix run path:.`. Outside Nix, see
[the library build contract](lib/meson.build) for the Wayland, EGL, GLES,
Pango/Cairo, fontconfig, XKB, GLib, JSON and stb dependencies.

Development tasks:

| Command          | Purpose                                            |
| ---------------- | -------------------------------------------------- |
| `just configure` | Configure the Meson debug build                    |
| `just build`     | Compile the application                            |
| `just run`       | Build and open Settings inside a Wayland session   |
| `just test`      | Run in-memory model tests                          |
| `just format`    | Format application source (not the library mirror) |
| `just lint`      | Run clang-tidy on application source               |

## Explore the prototype

- The **Overview** presents five task-oriented destinations and quick access
  to frequent settings. The rail stays short at every depth.
- Search from anywhere with **Ctrl+F**, including advanced settings and
  Umbriel binding actions. A single **Advanced** switch reveals advanced
  controls in their existing groups.
- **Bars & widgets** manages named bars and inherited monitor overrides.
  The widget editor shows Start, Center and End as compact sections; drag
  widgets within or across them, configure a widget, or add one from the
  in-window picker.
- **Dock** has its own behavior, layout, launcher, shape, effects and pinned
  application controls. Auto-hide includes Noctalia's three modes.
- **Desktop widgets** offers its own add-widget picker, preview and instance
  inspector.
- **Keyboard shortcuts** starts with the 73 bindings in Umbriel's packaged
  example. Add, edit, filter, delete and validate bindings, including actual
  actions, command arguments, mouse/wheel chords, and advanced release/submap
  properties. Desktop panel navigation keys are a separate editor.
  Recording a chord requests temporary Wayland keyboard-shortcut inhibition,
  so ordinary compositor bindings can be captured without executing them.
  The request is released after recording or on focus loss. Reserved
  shortcuts can still be typed manually if the compositor declines capture.
- **Displays** stages mock changes and requires confirmation within 15
  seconds; the preceding state is restored if confirmation is missed.
- **Default apps & files** models application and file-type associations
  using desktop-entry IDs and a compatible-application chooser, not a set of
  hard-coded browser switches.

Settings respects the negotiated xdg-decoration mode and does not draw its
own minimize, maximize or close buttons when the compositor chooses
server-side decorations.

See [UX and implementation notes](docs/design.md) for source provenance,
model ownership, and the remaining integration work.
