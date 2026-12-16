# Pollen Settings

A native C++23 settings prototype for Wayland. Changes live in memory until
the window closes. Display previews, shortcuts and commands leave the
running desktop alone.

## Run

From the repository root on NixOS, configure the debug build once.

```sh
cd settings
nix develop
just configure
just run
```

For later runs, use `just run` inside the development shell. After an
update to the dependencies, re-enter `nix develop` and run
`meson setup --reconfigure build-debug` before rebuilding.

Use `just run --page panels` or `just run --page shortcuts` to open a page
directly. Run `./build-debug/pollen-settings --help` for the list of pages.

To try an optimized build inside the development shell, run

```sh
meson setup build-release --buildtype=release
meson compile -C build-release
./build-release/pollen-settings
```

Build the installable package with `nix build path:.` or run it with
`nix run path:.` from `settings/`. Outside Nix, see [the library build
contract](lib/meson.build) for the UI dependencies and the image codecs,
including librsvg, WebP and JPEG XL.

| Command          | Purpose                                            |
| ---------------- | -------------------------------------------------- |
| `just configure` | Configure the Meson debug build                    |
| `just build`     | Compile the application                            |
| `just run`       | Build and open Settings inside a Wayland session   |
| `just test`      | Run in-memory model tests                          |
| `just banners`   | Regenerate the six category SVGs with Node.js      |
| `just format`    | Format application source (not the library mirror) |
| `just lint`      | Run clang-tidy on application source               |

## Explore the prototype

- Settings opens on **Look & feel**. Choose a category in the sidebar.
  The illustrations follow the built-in palette and light or dark mode.
- Open **Profile** at the bottom of the sidebar. Settings reads the display
  name and photo from AccountsService when available. Choose **Photo** to
  browse local images. **Reset page** restores the original profile.
  Edits never update the system account.
- Press **Ctrl+F** to search and **Enter** to open the first result.
  Settings opens the matching section and highlights the control.
  Choose **Expand All Settings Groups** to keep every section open.
- Try **Window layout** to compare Stacking, Scrolling, Dwindle and Master.
  Use **Windows & spaces** to set workspace rules, group windows into
  scratchpads or customize animations.
- **Bars & widgets** lets you arrange widgets across Start, Center and End.
  Try an override to change a bar on one monitor.
- **Keyboard shortcuts** supports recording a chord, checking conflicts and
  editing commands. The recorder requests temporary Wayland shortcut
  inhibition and releases it after capture or on focus loss.
- **Displays** stages a layout for 15 seconds. If you skip confirmation,
  the previous layout returns.

Settings respects the negotiated xdg-decoration mode and does not draw its
own minimize, maximize or close buttons when the compositor chooses
server-side decorations.

See [UX and implementation notes](docs/design.md) for source provenance,
model ownership, and the remaining integration work.
