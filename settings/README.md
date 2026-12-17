# Pollen Settings

A native C++23 settings app for Wayland. Settings saves Umbriel edits,
including shortcuts, in `$XDG_CONFIG_HOME/umbriel/settings.toml`
(usually `~/.config/umbriel/settings.toml`). Other components are still
previews and their changes last until the window closes.

Settings shows Umbriel’s packaged defaults with your saved changes applied.
It ignores the standalone `config.toml`, including its shortcuts and rules.
Opening Settings creates no file. Changing one shortcut saves just that
binding. **Restore default** removes an individual override, and **Reset
page** removes all changes on that page.

Settings sends confirmations, warnings and errors to the desktop notification
service. If the service is unavailable, messages appear in the window.
A failed save keeps **Retry** and **Discard** available in Settings.

## Current Umbriel limitations

Umbriel currently selects one root configuration file. It does not yet
load `settings.toml` automatically after its packaged defaults, so saved
changes can appear in Settings without taking effect in your session.

You can change what a default shortcut does. Removing it or moving it to
different keys requires Umbriel to support disabling the original binding.
**Add shortcut** leaves the original binding in place.

Adding a named scratchpad replaces the implicit scratchpad. Umbriel then
ignores the four default scratchpad shortcuts until you give each action
a target. In **Keyboard shortcuts**, choose **Enter manually** and append
the scratchpad name to each action, for example `scratchpad-toggle Notes`.

## Run

Run these commands from the repository root on NixOS.

```sh
nix develop
just run
```

The first run configures the Meson debug build. `just run` builds Settings
and its [shared toolkit](../toolkit/) and starts the app with the source
assets. Run `just configure` again after changing build dependencies.

Use `just run --page panels` or `just run --page shortcuts` to open a page
directly. `just run --help` lists the page IDs. For an optimized build,
use `just mode=release run`.

See [Nix packaging](../packaging/nix/README.md) to build the packages or
install Settings on NixOS.

Outside Nix, follow the [repository build instructions](../CONTRIBUTING.md#build).
The [toolkit build](../toolkit/meson.build) lists the UI and image codec
dependencies. Settings requires GLib 2.76 or newer and toml++ 3.4 or newer.
Settings is enabled by default. Use `-Dauto_features=disabled -Dtoolkit=true`
for a toolkit-only build.

| Command          | Purpose                                       |
| ---------------- | --------------------------------------------- |
| `just configure` | Configure the Meson debug build               |
| `just build`     | Compile all enabled components                |
| `just run`       | Build and open Settings in a Wayland session  |
| `just test`      | Run the toolkit and Settings tests            |
| `just banners`   | Regenerate the six category SVGs with Node.js |
| `just format`    | Format the project C++ sources                |
| `just lint`      | Run clang-tidy on the project C++ sources     |

### Check a save with Umbriel

Run `just check-umbriel` to validate a sample Settings save against
`../umbriel/examples/config.toml` using `../umbriel/build-debug/umbriel`.
To use another build, pass the binary and defaults file in that order.

The check uses a temporary home and `dbus-run-session`. It includes both
files explicitly, so it checks their combined contents without starting
a compositor or testing automatic loading. `just test` works without Umbriel.

## Explore the prototype

- Settings opens on **Look & Feel**. Choose a category in the sidebar.
  The illustrations follow the built-in palette and light or dark mode.
- Open **Profile** at the bottom of the sidebar. Settings reads the display
  name and photo from AccountsService when available. Choose **Photo** to
  browse local images. **Reset page** restores the original profile.
  Edits never update the system account.
- Press **Ctrl+F** to search and **Enter** to open the first result.
  Settings opens the matching section and highlights the control.
  Choose **Expand All Settings Groups** to keep every section open.
- Type an exact value beside a slider and press **Enter**. Settings snaps
  the value to the nearest step. On **System monitor**, the two handles
  set the activity and critical thresholds.
- Try **Window layout** to compare Stacking, Scrolling, Dwindle and Master.
  Use **Windows & Spaces** to set workspace rules, group windows into
  scratchpads or customize animations.
- **Bars & Widgets** lets you arrange widgets across Start, Center and End.
  Try an override to change a bar on one monitor. Choose **Inherit** for
  a widget’s font to follow the bar, or for the bar’s font to follow the
  interface font.
- In **Keyboard shortcuts**, edit a default to change what its keys do.
  Choose **Add shortcut** to assign different keys. The recorder checks
  defaults and saved changes in the current submap and keeps your previous
  choice if the keys are taken.
  **Enter manually** lets you type a modifier tap, mouse or wheel trigger
  and edit commands directly. Expand **Submaps** to choose a temporary
  set of shortcuts. Press **Ctrl+Enter** to save or **Esc** to go back.
  The recorder requests temporary Wayland shortcut
  inhibition and releases it after capture or on focus loss.
- **Displays** previews a layout inside Settings. Choose **Keep changes**
  within 15 seconds to save it. A timeout or **Revert** leaves the file alone.

Settings respects the negotiated xdg-decoration mode and does not draw its
own minimize, maximize or close buttons when the compositor chooses
server-side decorations.

## Source layout

Under `src/`, `catalog/` defines settings and pages, `model/` tracks edits,
and `umbriel/` reads and writes overrides. The window and page builders live
in `window/`, shared UI controls in `controls/`, and shortcut handling in
`shortcuts/`. Refresh `generated/` with the snapshot tool below.

## Refresh the settings catalog

The build uses checked-in snapshots. The catalog pairs Umbriel’s schema
with the settings enabled in its packaged `examples/config.toml`.
To refresh the snapshots, place the Noctalia and Umbriel checkouts beside
`pollen/` and run `npm ci --prefix settings/tools` once from the repository root.

In a private D-Bus session with an empty home and disposable XDG directories,
export `defaults.toml` with `noctalia config export full --credentials omit`
and `schema.json` with `umbriel config schema --json`. Then run
`just snapshots defaults.toml schema.json`.
