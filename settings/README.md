# Pollen Settings

A native C++23 settings app for Wayland. Settings talks to Umbriel over
[its control socket](../protocols/umbriel-ipc/) and talks to `pollen-desktop`
over [pollen-desktop-ipc](../protocols/pollen-desktop-ipc/) for built-in
palette queries (`Pollen` fallback when offline) and saving desktop settings
across appearance (`theme.*`, `shell.*`, `accessibility.font_scale`), wallpaper,
desktop widgets grid, panels (`control_center.*`, `shell.launcher.*`),
clipboard auto-paste, screenshots (`shell.screenshot.*`), notifications
(`notification.width`), audio (`audio.sound_theme`, `audio.spectrum_frame_rate`),
and system monitor (`system.monitor.*`). Unmapped desktop fields (panel
placement/shortcut/check lists, idle behaviors, hooks, fake plugins) and other
components remain local previews until their schemas align.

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

Settings refreshes desktop and Umbriel configuration and the display inventory in the background.
It defers refreshes while you edit a field, use an editor or have unsaved
display changes. If another client changed the same setting, discard your
pending edit to reload the latest values.

Editing a shortcut saves only that keybind. Moving or removing an inherited
shortcut disables the original keys with `"unbind"`. **Restore inherited
shortcut** removes a keybind override. Editing an ordered list such as window
rules saves the entire list. **Reset page** restores the inherited settings.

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

Use `just run settings --page panels` or `just run settings --page keybinds` to open a page
directly. `just run settings --help` lists the page IDs. For an optimized build,
use `just mode=release run settings`.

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
  The illustrations follow light or dark mode.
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
  Try an override to change a bar on one monitor. Choose **Inherit** for
  a widget’s font to follow the bar, or for the bar’s font to follow the
  interface font.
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

Settings respects the negotiated xdg-decoration mode and does not draw its
own minimize, maximize or close buttons when the compositor chooses
server-side decorations.

## Source layout

Under `src/`, `catalog/` defines settings, pages, and shortcut actions directly in C++,
`model/` tracks edits, `backends/desktop/` and `backends/umbriel/` map edits to each program’s IPC requests,
`platform/` wraps Wayland extensions, `ui/` holds shared controls, `app/` hosts the
window shell, and `features/` contains the editors and page views.

For each new action added to `src/features/keybinds/keybinds.cpp`, add a short
title under `settings.keybinds.actions` in `assets/translations/en.json`.
