# Pollen Settings

A native C++23 settings app for Wayland. Settings talks to Umbriel over
[its control socket](../protocols/umbriel-ipc/) and talks to `pollen-desktop`
over [pollen-desktop-ipc](../protocols/pollen-desktop-ipc/). Desktop supplies
palettes and app templates and saves desktop preferences, including
launcher layouts, bar widgets, monitor overrides, panel placement, hooks and
plugin selections. Settings uses the bundled Pollen palette while disconnected.

In **App theming**, select a built-in tile to toggle it or hover to see the
full output paths. Choose **Add template** to search community apps and
review the files and scripts before enabling automatic updates.

## Enable Umbriel editing

Use a version of Umbriel that supports `config-dump` and `config-overrides`.
For a standalone session, start Umbriel with an overrides file.

```sh
umbriel --overrides "${XDG_STATE_HOME:-$HOME/.local/state}/pollen/umbriel.toml"
```

Without `--overrides`, pages such as **Keyboard shortcuts** and **Window
rules** show setup instructions. On shared pages, other controls still work.

Umbriel resolves `config.toml` and its includes, then applies saved overrides.
Opening Settings creates no file. Umbriel validates, saves and applies edits.
Temporary overrides take priority in the running session and stay out of
saved changes.

Settings subscribes to desktop changes and applies new colors even while editing.
It polls Umbriel and the display inventory, and polls the desktop while disconnected.
It defers refreshes while you edit a field, use an editor or have unsaved
display changes. If another client changed the same setting, discard your
pending edit to reload the latest values.

Editing a shortcut saves only that keybind. Moving or removing an inherited
shortcut disables the original keys with `"unbind"`. Editing an ordered list such
as window rules saves the entire list. The reset arrow beside a name removes its
overrides and appears only when there are some. The desktop drops an override that
changes nothing, so returning to the default also clears the arrow.

Settings sends confirmations, warnings and errors to the desktop notification
service. If the service is unavailable, messages appear in the window.
A failed save keeps **Retry** and **Discard** available in Settings.

### Display preview

**Preview** requires Umbriel's `output-preview`, `output-confirm` and
`output-revert` commands and a session started with `--overrides`. An
existing runtime display override or another active preview blocks it.

Umbriel applies the draft, including resets to automatic values, for
15 seconds. **Keep changes** saves it. **Revert**, **Esc** or closing
Settings cancels it. Umbriel restores the previous layout on timeout
even if Settings crashes.

## Run

Run these commands from the repository root on NixOS.

```sh
nix develop
just run settings
```

The first run configures the Meson debug build. `just run settings` builds Settings
and its [shared toolkit](../toolkit/) and starts the app. You can also run
`./build-debug/settings/pollen-settings` directly after building. Meson
links both asset directories into the build tree. Run `just configure`
again after changing build dependencies.

Use `just run settings --page control-center` or `just run settings --page keybinds` to open a page
directly. `just run settings --help` lists the page IDs. For an optimized build,
use `just run settings release`. Inside `settings/`, use `just run` or `just run release`.
To preview first-login setup from that directory, use `just run release --welcome` with Pollen Desktop and Umbriel running.

See [Nix packaging](../packaging/nix/README.md) to build the packages or
install Settings on NixOS.

Outside Nix, follow the [repository build instructions](../CONTRIBUTING.md#build).
The [toolkit build](../toolkit/meson.build) lists the UI and image codec
dependencies. Settings requires GLib 2.76 or newer and nlohmann_json.
Settings is enabled by default. Use `-Dauto_features=disabled -Dtoolkit=true`
for a toolkit-only build.

| Command          | Purpose                                       |
| ---------------- | --------------------------------------------- |
| `just configure` | Configure the Meson debug build               |
| `just build`     | Compile all enabled components                |
| `just run settings` | Build and open Settings in a Wayland session |
| `just test`      | Build and run all enabled test suites         |
| `just banners`   | Regenerate the category SVGs with Node.js     |
| `just format`    | Format the project C++ sources                |
| `just lint`      | Run clang-tidy on the project C++ sources     |

### Check the Umbriel client

`just test settings-umbriel settings-umbriel-defaults` tests loading,
editing and resetting settings over a private socket, without a compositor.

## Explore the prototype

- Settings opens on **Look & Feel**. Choose a category in the sidebar.
  The illustrations follow light or dark mode.
- In **Connections**, expand **Network** to edit saved profiles. Under
  **Bluetooth**, choose an adapter or open **Paired devices** to rename,
  trust or forget a device. Use **Control Center** to join a network,
  pair a device or reconnect.
- Open **Profile** at the bottom of the sidebar. Settings reads the display
  name and photo from AccountsService when available. Choose **Photo** to
  browse local images. The reset arrow beside **Desktop appearance** restores the original.
  Edits never update the system account.
- Press **Ctrl+F** to search and **Enter** to open the first result.
  Settings opens the matching section and highlights the control.
- Select a heading with a down arrow to show the rest of that section
  below its common settings. You can keep several sections open at once.
- Type an exact value beside a slider and press **Enter**. Settings snaps
  the value to the nearest step. On **Resource monitor**, the two handles
  set the activity and critical thresholds.
- Try **Window layout** to compare Stacking, Scrolling, Dwindle and Master.
  Use **Windows & Workspaces** to set workspace rules, group windows into
  scratchpads or customize animations. Choose a scratchpad in a shortcut
  or window rule. Settings updates both when you rename a scratchpad and
  asks where to move references when you remove one while others remain.
- In **Window rules** or **Layer rules**, choose **Add rule** and pick an
  open app or layer. Use **Enter manually** for a pattern or an app that
  isn't running. Choose what to change and use **Add setting** for more
  options. Press **Ctrl+Enter** to save or **Esc** to cancel.
- **Bars & Widgets** lets you arrange widgets across Start, Center and End.
  Click **Dock** on the bottom bar to pin apps or group windows by workspace.
  Add another Dock to a thin top bar for a compact window list with its own pins.
  Use **Fit to contents** to center a bar around its widgets. Reserving
  space still covers the entire screen edge. Use a monitor override to
  change the layout on one display. Reset a widget’s font to follow the bar,
  or the bar’s font to follow the interface font.
- In **Keyboard shortcuts**, edit an inherited shortcut to change its
  keys or action. The recorder keeps your previous choice if the keys
  are taken in the current submap. Changing the **Mod** key keeps all
  keybinds and flags shortcuts that now use the same physical keys.
  Expand **Advanced** to set a cooldown, choose a submap or control when
  a shortcut can run. Turn on **Enter manually** there to type a modifier
  tap, mouse button or wheel trigger and edit commands directly.
  Press **Ctrl+Enter** to save or **Esc** to go back.
  The recorder requests temporary Wayland shortcut
  inhibition and releases it after capture or on focus loss.
- **Displays** uses Umbriel’s `outputs` reply for monitor identities and
  supported modes. Drag the numbered screens to arrange them, then
  [preview the layout](#display-preview).

Settings and Welcome let the compositor choose who draws the window controls
through xdg-decoration. Both hide their own buttons when it selects
server-side decorations. Turning off **Show window controls in Settings**
under **Look & Feel → Window style → Show more** hides the buttons in Settings
and requests client-side decorations. Welcome keeps its usual close button
when the compositor leaves it undecorated.

## Source layout

Under `src/`, `catalog/` defines settings, pages, and shortcut actions directly in C++,
`model/` tracks edits, `backends/desktop/` and `backends/umbriel/` map edits to each program’s IPC requests,
`platform/` wraps Wayland extensions, `ui/` holds shared controls, `app/` hosts the
window shell, and `features/` contains the editors and page views.

For each new action added to `src/features/keybinds/keybinds.cpp`, add a short
title under `settings.keybinds.actions` in `assets/translations/en.json`.
