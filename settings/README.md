# Pollen Settings

A native C++23 settings app for Wayland. Settings talks to Umbriel over
[its control socket](../protocols/umbriel-ipc/). Other components are
previews and their changes last until the window closes.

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

Settings refreshes the configuration and display inventory in the background.
It defers refreshes while you edit a field, use an editor or have unsaved
display changes. If another client changed the same setting, discard your
pending edit to reload the latest values.

Editing a shortcut saves only that binding. Moving or removing an inherited
shortcut disables the original keys with `"unbind"`. **Restore inherited
shortcut** removes a binding override. Editing an ordered list such as window
rules saves the entire list. **Reset page** restores the inherited settings.

Settings sends confirmations, warnings and errors to the desktop notification
service. If the service is unavailable, messages appear in the window.
A failed save keeps **Retry** and **Discard** available in Settings.

### Display preview

**Preview** applies a temporary `output` override through Umbriel. **Keep
changes** saves the layout. **Revert**, a 15-second timeout or closing
Settings normally removes the preview. A reset to automatic placement or
mode can only take effect when the saved override is removed. Settings
flags these resets before you confirm. Existing runtime display overrides
block a preview.

**The countdown runs in Settings.** If Settings crashes or is forcibly
stopped, the temporary layout can remain active until logout. Check
`umbriel config dump` first. If `runtime_overrides.output` contains only
the abandoned preview, run `umbriel config unset output` to clear it.
This command clears every temporary display override in the session.

## Run

Run these commands from the repository root on NixOS.

```sh
nix develop
just run
```

The first run configures the Meson debug build. `just run` builds Settings
and its [shared toolkit](../toolkit/) and starts the app. You can also run
`./build-debug/settings/pollen-settings` directly after building. Meson
links both asset directories into the build tree. Run `just configure`
again after changing build dependencies.

Use `just run --page panels` or `just run --page shortcuts` to open a page
directly. `just run --help` lists the page IDs. For an optimized build,
use `just mode=release run`.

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
| `just run`       | Build and open Settings in a Wayland session  |
| `just test`      | Run the toolkit and Settings tests            |
| `just banners`   | Regenerate the category SVGs with Node.js     |
| `just format`    | Format the project C++ sources                |
| `just lint`      | Run clang-tidy on the project C++ sources     |

### Check the Umbriel client

`just check-umbriel` tests loading, editing and resetting settings over a
private socket. Pass a saved JSON response to `just check-umbriel dump.json`
to check that Settings can also load those layers. The fixture must contain
the contents of the `ok` object from `config-dump`. These checks run without
a compositor.

## Explore the prototype

- Settings opens on **Look & Feel**. Choose a category in the sidebar.
  The illustrations follow the built-in palette and light or dark mode.
- In **Connections**, open **Network** or **Bluetooth** to try the sample
  controls. They leave the computer’s connections unchanged.
- Open **Profile** at the bottom of the sidebar. Settings reads the display
  name and photo from AccountsService when available. Choose **Photo** to
  browse local images. **Reset page** restores the original profile.
  Edits never update the system account.
- Press **Ctrl+F** to search and **Enter** to open the first result.
  Settings opens the matching section and highlights the control.
- Pages with one group show their controls directly. On longer pages,
  open as many groups as you need. **Expand All Settings Groups** opens
  every group by default.
- Type an exact value beside a slider and press **Enter**. Settings snaps
  the value to the nearest step. On **System monitor**, the two handles
  set the activity and critical thresholds.
- Try **Window layout** to compare Stacking, Scrolling, Dwindle and Master.
  Use **Windows & Spaces** to set workspace rules, group windows into
  scratchpads or customize animations. Choose a scratchpad in a shortcut
  or window rule. Settings updates both when you rename a scratchpad and
  asks where to move references when you remove one while others remain.
- In **Window rules** or **Layer rules**, choose **Add rule** and pick an
  open app or layer. Use **Enter manually** for a pattern or an app that
  isn't running. Choose what to change and use **Add setting** for more
  options. Press **Ctrl+Enter** to save or **Esc** to cancel.
- **Bars & Widgets** lets you arrange widgets across Start, Center and End.
  Try an override to change a bar on one monitor. Choose **Inherit** for
  a widget’s font to follow the bar, or for the bar’s font to follow the
  interface font.
- In **Keyboard shortcuts**, edit an inherited shortcut to change its
  keys or action. The recorder keeps your previous choice if the keys
  are taken in the current submap. Changing the **Mod** key keeps all
  bindings and flags shortcuts that now use the same physical keys.
  Expand **Advanced** to set a cooldown, choose a submap or control when
  a shortcut can run. Turn on **Enter manually** there to type a modifier
  tap, mouse button or wheel trigger and edit commands directly.
  Press **Ctrl+Enter** to save or **Esc** to go back.
  The recorder requests temporary Wayland shortcut
  inhibition and releases it after capture or on focus loss.
- **Displays** uses Umbriel’s `outputs` reply for monitor identities and
  supported modes. Drag the numbered screens to arrange them, then
  [preview the layout](#display-preview).

Settings respects the negotiated xdg-decoration mode and does not draw its
own minimize, maximize or close buttons when the compositor chooses
server-side decorations.

## Source layout

Under `src/`, `catalog/` defines settings and pages, `model/` tracks edits,
and `umbriel/` maps settings to Umbriel IPC requests. The window and page builders live
in `window/`, shared UI controls in `controls/`, and shortcut handling in
`shortcuts/`. Refresh `generated/` with the snapshot tool below.

## Refresh the settings catalog

The build uses checked-in snapshots. The catalog uses Umbriel’s schema
and action list. Values come from the running compositor.
For each new action, add a short title under `settings.bindings.actions` in
`assets/translations/en.json`. The picker also searches Umbriel’s descriptions.

To refresh the snapshots, place the Noctalia and Umbriel checkouts beside
`pollen/` and run `npm ci --prefix settings/tools` once from the repository root.

In a private D-Bus session with an empty home and disposable XDG directories,
export `defaults.toml` with `noctalia config export full --credentials omit`
and `schema.json` with `umbriel config schema --json`. Then run
`just snapshots defaults.toml schema.json`.
